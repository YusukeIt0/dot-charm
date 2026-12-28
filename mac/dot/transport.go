package main

import (
	"bytes"
	"context"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"net/http/httptrace"
	"net/netip"
	"net/url"
	"strconv"
	"strings"
	"sync/atomic"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

var rejected = errors.New("request rejected")
var uncertain = errors.New("no acknowledgement")
var gone = errors.New("subscription revoked")

// This private diagnostic accepts only the service's own hosts. No
// redirects, environment proxy, alternate port, or caller-controlled headers.
func destination(raw string, sheet bool) bool {
	if len(raw) > 8192 || strings.ContainsAny(raw, "\\\r\n\t#") {
		return false
	}
	u, err := url.Parse(raw)
	if err != nil || u.Scheme != "https" || u.User != nil || u.Host != u.Hostname() || u.Path == "" {
		return false
	}
	host := u.Hostname()
	if sheet {
		return host == "cdn.openai.com" || strings.HasSuffix(host, ".oaiusercontent.com")
	}
	return host == "chatgpt.com" || strings.HasSuffix(host, ".chatgpt.com") ||
		host == "openai.com" || strings.HasSuffix(host, ".openai.com")
}

var special = []netip.Prefix{
	netip.MustParsePrefix("0.0.0.0/8"), netip.MustParsePrefix("100.64.0.0/10"),
	netip.MustParsePrefix("192.0.0.0/24"), netip.MustParsePrefix("192.0.2.0/24"),
	netip.MustParsePrefix("192.88.99.0/24"), netip.MustParsePrefix("198.18.0.0/15"),
	netip.MustParsePrefix("198.51.100.0/24"), netip.MustParsePrefix("203.0.113.0/24"),
	netip.MustParsePrefix("240.0.0.0/4"), netip.MustParsePrefix("2001::/23"),
	netip.MustParsePrefix("2001:db8::/32"), netip.MustParsePrefix("2002::/16"),
	netip.MustParsePrefix("3fff::/20"),
}

func public(ip netip.Addr) bool {
	ip = ip.Unmap()
	if !ip.IsGlobalUnicast() || ip.IsPrivate() || ip.Zone() != "" {
		return false
	}
	if ip.Is6() && ip.As16()[0]>>5 != 1 {
		return false
	} // IPv6 global unicast 2000::/3
	for _, block := range special {
		if block.Contains(ip) {
			return false
		}
	}
	return true
}

const requestTimeout = 12 * time.Second

func dial(ctx context.Context, network, addr string) (net.Conn, error) {
	host, port, err := net.SplitHostPort(addr)
	if err != nil || port != "443" {
		return nil, rejected
	}
	// The HTTP transport may detach a dial from the request's deadline.
	ctx, cancel := context.WithTimeout(ctx, requestTimeout)
	defer cancel()
	ips, err := net.DefaultResolver.LookupNetIP(ctx, "ip", host)
	if err != nil {
		return nil, rejected
	}
	var d net.Dialer
	return connectPublic(ctx, network, ips, d.DialContext)
}

// Give the other address family the first fallback, even when the resolver
// returns several unreachable addresses from the preferred family first.
func connectPublic(ctx context.Context, network string, ips []netip.Addr, connect func(context.Context, string, string) (net.Conn, error)) (net.Conn, error) {
	var targets []netip.Addr
	alternate := -1
	for _, ip := range ips {
		ip = ip.Unmap()
		if !public(ip) {
			continue
		}
		if len(targets) > 0 && alternate < 0 && ip.Is4() != targets[0].Is4() {
			alternate = len(targets)
		}
		targets = append(targets, ip)
	}
	if alternate > 1 {
		ip := targets[alternate]
		copy(targets[2:], targets[1:alternate])
		targets[1] = ip
	}

	// Race only TCP handshakes to the checked IPs. The HTTP transport owns
	// TLS for the original host and sends the request on just one connection.
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	results := make(chan net.Conn)
	start := func(ip netip.Addr) {
		go func() {
			conn, err := connect(ctx, network, net.JoinHostPort(ip.String(), "443"))
			if err != nil {
				conn = nil
			}
			select {
			case results <- conn:
				return
			case <-ctx.Done():
				if conn != nil {
					conn.Close()
				}
			}
		}()
	}
	const delay = 250 * time.Millisecond
	timer := time.NewTimer(delay)
	defer timer.Stop()
	for pending := 0; pending > 0 || len(targets) > 0; {
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		var tick <-chan time.Time
		if len(targets) > 0 {
			start(targets[0])
			targets = targets[1:]
			pending++
			if len(targets) > 0 {
				timer.Reset(delay)
				tick = timer.C
			}
		}
		select {
		case <-ctx.Done():
			return nil, ctx.Err()
		case <-tick:
		case conn := <-results:
			pending--
			if conn != nil {
				if ctx.Err() != nil {
					conn.Close()
					return nil, ctx.Err()
				}
				return conn, nil
			}
		}
	}
	return nil, rejected
}

func client() *http.Client {
	return &http.Client{Timeout: requestTimeout,
		Transport:     &http.Transport{DialContext: dial, DisableCompression: true, DisableKeepAlives: true, MaxResponseHeaderBytes: 32 << 10},
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
}

func (b *bridge) download(raw string) ([]byte, error) {
	buf, err := b.fetchFile(context.Background(), raw)
	if err != nil {
		return nil, err
	}
	return pet.Pack(buf)
}

func (b *bridge) fetchFile(ctx context.Context, raw string) ([]byte, error) {
	if !destination(raw, true) {
		return nil, rejected
	}
	req, e := http.NewRequestWithContext(ctx, http.MethodGet, raw, nil)
	if e != nil {
		return nil, rejected
	}
	resp, e := b.http.Do(req)
	if e != nil {
		return nil, rejected
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK || resp.ContentLength > pet.MaxBytes {
		return nil, rejected
	}
	buf, e := io.ReadAll(io.LimitReader(resp.Body, pet.MaxBytes+1))
	if e != nil || len(buf) > pet.MaxBytes {
		return nil, rejected
	}
	return buf, nil
}

func sign(key []byte, id, stamp string, body []byte) string {
	mac := hmac.New(sha256.New, key)
	mac.Write([]byte(id + "." + stamp + "."))
	mac.Write(body)
	return "v1," + base64.StdEncoding.EncodeToString(mac.Sum(nil))
}

func (b *bridge) post(s *subscription, id string, data any, challenge string) error {
	return b.deliver(context.Background(), s, id, data, challenge, nil)
}

// A callback can be lost after a spoken request has already started work.
// Retry a voice request only when transport tracing proves it never obtained
// a connection. A missing trace or any HTTP response rules out a retry.
func (b *bridge) deliver(ctx context.Context, s *subscription, id string, data any, challenge string, voice *question) error {
	if !destination(s.URL, false) || len(s.Key) < 24 || len(s.Key) > 64 {
		return rejected
	}
	body, e := json.Marshal(data)
	if e != nil {
		return rejected
	}
	for attempt := 0; attempt < 3; attempt++ {
		if attempt > 0 {
			select {
			case <-ctx.Done():
				return rejected
			case <-time.After(time.Duration(1<<(attempt-1)) * time.Second):
			}
			if voice != nil && b.update(func(current *state) error {
				if current.Subscription == nil || current.Subscription.ID != s.ID || b.chat.pending != voice {
					return rejected
				}
				*s = *current.Subscription
				return nil
			}) != nil {
				return rejected
			}
		}
		now := b.now()
		if !now.Before(s.Expires) {
			return rejected
		}
		req, e := http.NewRequestWithContext(ctx, http.MethodPost, s.URL, bytes.NewReader(body))
		if e != nil {
			return rejected
		}
		stamp := strconv.FormatInt(now.Unix(), 10)
		sig := sign(s.Key, id, stamp, body)
		if len(s.Previous) > 0 && now.Before(s.RotateUntil) {
			sig += " " + sign(s.Previous, id, stamp, body)
		}
		req.Header.Set("Content-Type", "application/json")
		req.Header.Set("webhook-id", id)
		req.Header.Set("webhook-timestamp", stamp)
		req.Header.Set("webhook-signature", sig)
		req.Header.Set("X-MCP-Subscription-Id", s.ID)
		var dialing, connected atomic.Bool
		if voice != nil {
			trace := &httptrace.ClientTrace{
				GetConn: func(string) { dialing.Store(true) },
				GotConn: func(httptrace.GotConnInfo) { connected.Store(true) },
			}
			req = req.WithContext(httptrace.WithClientTrace(req.Context(), trace))
		}
		resp, e := b.http.Do(req)
		if e != nil {
			if challenge != "" {
				return rejected
			}
			if voice != nil && (!dialing.Load() || connected.Load()) {
				return uncertain
			}
			continue
		}
		payload, e := io.ReadAll(io.LimitReader(resp.Body, 4097))
		resp.Body.Close()
		code := resp.StatusCode
		if code == http.StatusGone {
			return gone
		}
		if code >= 200 && code < 300 {
			if challenge == "" {
				return nil
			}
			var echo struct{ Challenge string }
			if e == nil && len(payload) <= 4096 && json.Unmarshal(payload, &echo) == nil &&
				hmac.Equal([]byte(echo.Challenge), []byte(challenge)) {
				return nil
			}
			return rejected
		}
		if challenge != "" || (code < 500 && code != 429 && code != 408) {
			return rejected
		}
		if voice != nil {
			return uncertain
		}
	}
	return rejected
}

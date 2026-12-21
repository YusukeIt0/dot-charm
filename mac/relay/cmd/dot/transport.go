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
	"net/netip"
	"net/url"
	"strconv"
	"strings"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/pet"
)

var rejected = errors.New("request rejected")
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

func dial(ctx context.Context, network, addr string) (net.Conn, error) {
	host, port, err := net.SplitHostPort(addr)
	if err != nil || port != "443" {
		return nil, rejected
	}
	ips, err := net.DefaultResolver.LookupNetIP(ctx, "ip", host)
	if err != nil {
		return nil, rejected
	}
	var d net.Dialer
	for _, ip := range ips {
		if !public(ip) {
			continue
		}
		// Connect to exactly the checked address. Transport still checks
		// the certificate against the original URL's host.
		conn, e := d.DialContext(ctx, network, net.JoinHostPort(ip.String(), port))
		if e == nil {
			return conn, nil
		}
	}
	return nil, rejected
}

func client() *http.Client {
	return &http.Client{Timeout: 12 * time.Second,
		Transport:     &http.Transport{DialContext: dial, DisableCompression: true, DisableKeepAlives: true, MaxResponseHeaderBytes: 32 << 10},
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
}

func (b *bridge) download(raw string) ([]byte, error) {
	if !destination(raw, true) {
		return nil, rejected
	}
	resp, e := b.http.Get(raw)
	if e != nil {
		return nil, rejected
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK || resp.ContentLength > pet.MaxBytes {
		return nil, rejected
	}
	buf, e := io.ReadAll(io.LimitReader(resp.Body, pet.MaxBytes+1))
	if e != nil {
		return nil, rejected
	}
	return pet.Pack(buf)
}

func sign(key []byte, id, stamp string, body []byte) string {
	mac := hmac.New(sha256.New, key)
	mac.Write([]byte(id + "." + stamp + "."))
	mac.Write(body)
	return "v1," + base64.StdEncoding.EncodeToString(mac.Sum(nil))
}

func (b *bridge) post(s *subscription, id string, data any, challenge string) error {
	if !destination(s.URL, false) || len(s.Key) < 24 || len(s.Key) > 64 {
		return rejected
	}
	body, e := json.Marshal(data)
	if e != nil {
		return rejected
	}
	for attempt := 0; attempt < 3; attempt++ {
		if attempt > 0 {
			time.Sleep(time.Duration(1<<(attempt-1)) * time.Second)
		}
		now := b.now()
		if !now.Before(s.Expires) {
			return rejected
		}
		req, e := http.NewRequest(http.MethodPost, s.URL, bytes.NewReader(body))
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
		resp, e := b.http.Do(req)
		if e != nil {
			if challenge != "" {
				return rejected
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
	}
	return rejected
}

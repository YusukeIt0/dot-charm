package main

import (
	"bytes"
	"crypto/sha256"
	"crypto/tls"
	"crypto/x509"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/watchpair"
)

func enrollment(t *testing.T, host string) (*watchpair.Pair, []byte) {
	t.Helper()
	dir := t.TempDir()
	if e := os.Chmod(dir, 0700); e != nil {
		t.Fatal(e)
	}
	if e := watchpair.Write(dir, "watch-host", []byte(host)); e != nil {
		t.Fatal(e)
	}
	if s, e := watchpair.ForUSB(dir, "board", false); e != nil || len(s) != 0 {
		t.Fatal("inspect")
	}
	if _, e := watchpair.Load(dir); !os.IsNotExist(e) {
		t.Fatal("premature registration")
	}
	slot, e := watchpair.ForUSB(dir, "board", true)
	if e != nil {
		t.Fatal(e)
	}
	p, e := watchpair.Load(dir)
	if e != nil {
		t.Fatal(e)
	}
	again, e := watchpair.ForUSB(dir, "board", true)
	if e != nil || !bytes.Equal(slot, again) {
		t.Fatal("changed identity")
	}
	if _, e = watchpair.ForUSB(dir, "different-board", true); e == nil {
		t.Fatal("unrelated watch")
	}
	return p, slot
}

func TestPairedPetTransfer(t *testing.T) {
	p, slot := enrollment(t, "watch.example.ts.net")
	_, other := enrollment(t, "second.user.ts.net")
	if bytes.Equal(slot, other) {
		t.Fatal("shared credential")
	}
	cert := func(b []byte) tls.Certificate {
		pair, e := tls.X509KeyPair(bytes.TrimRight(b[1280:2304], "\x00"), bytes.TrimRight(b[2304:], "\x00"))
		if e != nil {
			t.Fatal(e)
		}
		return pair
	}
	roots := x509.NewCertPool()
	if !roots.AppendCertsFromPEM(bytes.TrimRight(slot[256:1280], "\x00")) {
		t.Fatal("watch trust")
	}
	// The watch sends the exact bytes it received during USB installation.
	host := string(bytes.TrimRight(slot[:256], "\x00"))
	if host != p.Host {
		t.Fatal("wrong endpoint")
	}
	dir, e := os.MkdirTemp("", "pet-")
	if e != nil {
		t.Fatal(e)
	}
	defer os.RemoveAll(dir)
	src := images(filepath.Join(dir, "p"))
	ln, e := net.Listen("unix", string(src))
	if e != nil {
		t.Fatal(e)
	}
	defer ln.Close()
	data := bytes.Repeat([]byte{13}, watchpair.AtlasSize)
	digest := sha256.Sum256(data)
	go func() {
		for {
			c, e := ln.Accept()
			if e != nil {
				return
			}
			var op [1]byte
			if _, e = io.ReadFull(c, op[:]); e == nil {
				if op[0] == 'M' {
					var saved [32]byte
					if _, err := io.ReadFull(c, saved[:]); err != nil || saved != digest {
						c.Close()
						continue
					}
				}
				if op[0] == '?' {
					c.Write([]byte{1})
				} else {
					c.Write(digest[:])
					c.Write(data)
				}
			}
			c.Close()
		}
	}()
	if src.load(true) == nil {
		t.Fatal("no Pet")
	}
	var service *petService
	if service.status() != "" {
		t.Fatal("no listener")
	}
	service = &petService{source: src}
	service.setCapabilities(1)
	server := httptest.NewUnstartedServer(service)
	server.TLS, e = p.TLS()
	if e != nil {
		t.Fatal(e)
	}
	server.StartTLS()
	defer server.Close()
	client := func(cs ...tls.Certificate) *http.Client {
		return &http.Client{Transport: &http.Transport{TLSClientConfig: &tls.Config{RootCAs: roots, ServerName: host, Certificates: cs, MinVersion: tls.VersionTLS12, MaxVersion: tls.VersionTLS12}, DisableKeepAlives: true}}
	}
	for _, denied := range []*http.Client{client(), client(cert(other))} {
		for _, route := range []string{"/v1/pet", "/v1/image"} {
			if resp, e := denied.Get(server.URL + route); e == nil {
				resp.Body.Close()
				t.Fatal("foreign access")
			}
		}
	}
	watch := client(cert(slot))
	if resp, e := watch.Get(server.URL + "/"); e != nil || resp.StatusCode != 404 {
		t.Fatal("unexpected route", e)
	} else {
		resp.Body.Close()
	}
	resp, e := watch.Get(server.URL + "/v1/pet")
	if e != nil {
		t.Fatal(e)
	}
	body, e := io.ReadAll(resp.Body)
	resp.Body.Close()
	if e != nil || resp.StatusCode != 200 || !bytes.Equal(body, append(digest[:], data...)) || service.status() != "waiting" {
		t.Fatal("first delivery")
	}
	req, _ := http.NewRequest("GET", server.URL+"/v1/pet", nil)
	req.Header.Set("If-None-Match", resp.Header.Get("ETag"))
	ack, e := watch.Do(req)
	if e != nil {
		t.Fatal(e)
	}
	ack.Body.Close()
	if ack.StatusCode != 304 || service.status() != "delivered" {
		t.Fatal("missing confirmation")
	}

	// Exercise the separate wake-up on real paired TLS connections. It
	// cannot itself install anything, even when consent is already pending.
	req.Header.Set("X-Charm-Build", "3")
	req.Header.Set("X-Charm-Offer", "4")
	req.Header.Set("X-Charm-State", "ready")
	req.Header.Set("X-Charm-Ticket", "21")
	response, err := watch.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	response.Body.Close()
	click := time.Now()
	if service.updates.display(event{}, 4, click).WatchUpdate != "watchConnecting" {
		t.Fatal("no confirmed offer")
	}
	listen, _ := http.NewRequest("GET", server.URL+"/v1/watch", nil)
	listen.Header.Set("X-Charm-Offer", "4")
	listen.Header.Set("X-Charm-Stage", "wait")
	watch.Timeout = 5 * time.Second
	hint, err := watch.Do(listen)
	if err != nil {
		t.Fatal(err)
	}
	hint.Body.Close()
	if hint.StatusCode != 200 || hint.Header.Get("X-Charm-Install") != "" {
		t.Fatal("wake")
	}
	command, err := watch.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	command.Body.Close()
	if command.StatusCode != 204 || command.Header.Get("X-Charm-Install") != "4" || number(command.Header.Get("X-Charm-Remaining-Ms")) == 0 {
		t.Fatal("expected one short delivery")
	}
	t.Logf("paired loopback from click to command %v", time.Since(click))
	listen.Header.Set("X-Charm-Stage", "installing")
	listen.Header.Set("X-Charm-Ticket", "21")
	receipt, err := watch.Do(listen)
	if err != nil {
		t.Fatal(err)
	}
	receipt.Body.Close()
	if service.updates.display(event{}, 0, time.Now()).WatchUpdate != "watchUpdating" {
		t.Fatal("receipt")
	}
}

func TestWatchContactExpires(t *testing.T) {
	now := time.Now()
	s := &petService{started: now}
	s.delivered.Store(true)
	if s.watchStatus(now.Add(6*time.Minute)) != "unknown" || s.watchStatus(now.Add(7*time.Minute)) != "silent" {
		t.Fatal("first contact timeout")
	}
	if s.watchStatus(now) != "unknown" {
		t.Fatal("cached delivery is not contact")
	}
	request := httptest.NewRequest("GET", "/v1/pet", nil)
	s.ServeHTTP(httptest.NewRecorder(), request)
	if s.watchStatus(now) != "unknown" {
		t.Fatal("unpaired client")
	}
	request.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{}}}
	s.ServeHTTP(httptest.NewRecorder(), request)
	if s.watchStatus(time.Now()) != "recent" || s.watchStatus(now.Add(7*time.Minute)) != "silent" {
		t.Fatal("contact window")
	}
}

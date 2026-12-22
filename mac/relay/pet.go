package main

import (
	"bytes"
	"crypto/sha256"
	"crypto/tls"
	"encoding/hex"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"sync/atomic"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/watchpair"
	"tailscale.com/tsnet"
)

type images string
type petService struct {
	listening    atomic.Bool
	sendingImage atomic.Bool
	updates      watchUpdate
	voice        speech
	worker       *speechWorker
	capabilities atomic.Uint32
	source       images
	delivered    atomic.Bool
	seen         atomic.Int64
	started      time.Time
}

func (s images) load(check bool) []byte { return s.read(check, "") }

func (s images) read(check bool, tag string) []byte {
	c, err := net.DialTimeout("unix", string(s), time.Second)
	if err != nil {
		return nil
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(5 * time.Second))
	op, n := byte('G'), 32+watchpair.AtlasSize
	if check {
		op, n = '?', 1
	}
	query := []byte{op}
	if !check && len(tag) == 66 && tag[0] == '"' && tag[65] == '"' {
		digest, err := hex.DecodeString(tag[1:65])
		if err == nil && hex.EncodeToString(digest) == tag[1:65] {
			query = append([]byte{'M'}, digest...)
		}
	}
	if _, e := c.Write(query); e != nil {
		return nil
	}
	buf := make([]byte, n)
	if _, e := io.ReadFull(c, buf); e != nil {
		return nil
	}
	if check {
		if buf[0] == 0 || buf[0] > 3 {
			return nil
		}
		return buf
	}
	h := sha256.Sum256(buf[32:])
	if !bytes.Equal(buf[:32], h[:]) {
		return nil
	}
	return buf
}
func (s *petService) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if r.TLS == nil || len(r.TLS.VerifiedChains) == 0 {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	if r.RequestURI == "/v1/emoji" {
		serveEmoji(w, r)
		return
	}
	if r.RequestURI == "/v1/inbox" {
		s.inbox(w, r)
		return
	}
	if r.RequestURI == "/v1/image" {
		s.image(w, r)
		return
	}
	if voiceRoute.MatchString(r.RequestURI) && s.capabilities.Load()&2 != 0 {
		s.seen.Store(time.Now().Unix())
		s.voice.serve(w, r, s.source)
		return
	}
	if r.Method == http.MethodGet && r.RequestURI == "/v1/watch" && r.ContentLength == 0 {
		s.seen.Store(time.Now().Unix())
		w.Header().Set("Cache-Control", "no-store")
		if r.Header.Get("X-Charm-Stage") == "wait" {
			s.updates.listen(w, r)
		} else {
			s.updates.progress(r, time.Now())
			w.WriteHeader(http.StatusNoContent)
		}
		return
	}
	if r.Method != http.MethodGet || r.RequestURI != "/v1/pet" || r.ContentLength != 0 {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	s.seen.Store(time.Now().Unix())
	s.updates.report(w, r, time.Now())
	if w.Header().Get("X-Charm-Install") != "" {
		// A Pet transfer must not consume the remaining delivery window.
		w.Header().Set("Cache-Control", "no-store")
		w.WriteHeader(http.StatusNoContent)
		return
	}
	b := s.source.read(false, r.Header.Get("If-None-Match"))
	w.Header().Set("Cache-Control", "no-store")
	if b == nil {
		w.WriteHeader(http.StatusNoContent)
		return
	}
	tag := "\"" + hex.EncodeToString(b[:32]) + "\""
	w.Header().Set("ETag", tag)
	if r.Header.Get("If-None-Match") == tag {
		s.delivered.Store(true)
		w.WriteHeader(http.StatusNotModified)
		return
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	s.delivered.Store(false)
	w.Header().Set("Content-Length", strconv.Itoa(len(b)))
	w.Write(b)
}

type publication struct {
	worker  *speechWorker
	dir     string
	node    *tsnet.Server
	source  images
	server  *http.Server
	service *petService
	domain  string
	done    chan struct{}
}

func (p *publication) close() {
	if p.server != nil {
		p.server.Close()
		p.service.setCapabilities(0)
		<-p.done
		p.server = nil
		p.service = nil
	}
}
func (p *publication) refresh(ready bool) bool {
	hosts := p.node.CertDomains()
	if !ready || len(hosts) == 0 || !watchpair.ValidHost(hosts[0]) {
		p.close()
		if p.domain != "" {
			os.Remove(filepath.Join(p.dir, "watch-host"))
			p.domain = ""
		}
		return !ready
	}
	host := hosts[0]
	if p.domain != host {
		p.close()
		if watchpair.Write(p.dir, "watch-host", []byte(host)) != nil {
			return false
		}
		p.domain = host
	}
	flags := p.source.load(true)
	if flags == nil {
		p.close()
		return true
	}
	if p.server != nil {
		select {
		case <-p.done:
			p.service.setCapabilities(0)
			p.server = nil
			p.service = nil
		default:
			p.service.setCapabilities(flags[0])
			return true
		}
	}
	pair, err := watchpair.Load(p.dir)
	if os.IsNotExist(err) {
		return true
	}
	if err != nil || pair.Host != host {
		return false
	}
	config, err := pair.TLS()
	if err != nil {
		return false
	}
	ln, err := p.node.ListenFunnel("tcp", ":443", tsnet.FunnelOnly(), tsnet.FunnelTLSConfig(config))
	if err != nil {
		return false
	}
	p.start(ln, flags[0])
	return true
}
func (s *petService) setCapabilities(flags byte) {
	previous := s.capabilities.Swap(uint32(flags))
	if previous&2 != 0 && flags&2 == 0 {
		s.voice.enable(false)
		if s.worker != nil {
			s.worker.stop()
		}
	} else if previous&2 == 0 && flags&2 != 0 {
		s.voice.enable(true)
		if s.worker != nil {
			s.worker.warm()
		}
	}
	if flags&1 == 0 {
		s.delivered.Store(false)
	}
}
func (p *publication) start(ln net.Listener, flags byte) {
	p.service = &petService{source: p.source, worker: p.worker, started: time.Now()}
	if p.worker != nil {
		p.service.voice.recognize = p.worker.transcribe
	}
	p.service.setCapabilities(flags)
	server := &http.Server{Handler: p.service, ReadHeaderTimeout: 8 * time.Second, ReadTimeout: 65 * time.Second, WriteTimeout: 90 * time.Second, MaxHeaderBytes: 4096,
		TLSNextProto: map[string]func(*http.Server, *tls.Conn, http.Handler){}}
	// A paired watch can reuse one connection between five-minute Pet checks.
	// Allow a small margin for the next HEAD without extending active requests.
	server.IdleTimeout = 5*time.Minute + 10*time.Second
	done := make(chan struct{})
	p.server, p.done = server, done
	go func() { defer close(done); _ = server.Serve(ln) }()
}

func (s *petService) status() string {
	if s == nil || s.capabilities.Load()&1 == 0 {
		return ""
	}
	if s.delivered.Load() {
		return "delivered"
	}
	return "waiting"
}

// A correctly authenticated request proves recent contact, not a permanent
// connection. The watch normally checks its Pet every five minutes.
func (s *petService) watchStatus(now time.Time) string {
	if s == nil {
		return ""
	}
	last := s.seen.Load()
	const window = 6 * time.Minute
	if last == 0 {
		if !s.started.IsZero() && now.Sub(s.started) > window {
			return "silent"
		}
		return "unknown"
	}
	elapsed := now.Sub(time.Unix(last, 0))
	if elapsed < 0 || elapsed > window {
		return "silent"
	}
	return "recent"
}

func (p *publication) update(e event) event {
	if !p.refresh(e.State == "ready") && e.State == "ready" {
		return event{State: "retry"}
	}
	e.Pet = p.service.status()
	e.Watch = p.service.watchStatus(time.Now())
	return e
}

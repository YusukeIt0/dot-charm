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
	source    images
	delivered atomic.Bool
}

func (s images) load(check bool) []byte {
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
	if _, e := c.Write([]byte{op}); e != nil {
		return nil
	}
	buf := make([]byte, n)
	if _, e := io.ReadFull(c, buf); e != nil {
		return nil
	}
	if check {
		if buf[0] != 1 {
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
	if r.Method != http.MethodGet || r.RequestURI != "/v1/pet" || r.ContentLength != 0 || r.TLS == nil || len(r.TLS.VerifiedChains) == 0 {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	b := s.source.load(false)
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
	if p.source.load(true) == nil {
		p.close()
		return true
	}
	if p.server != nil {
		select {
		case <-p.done:
			p.server = nil
			p.service = nil
		default:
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
	p.start(ln)
	return true
}
func (p *publication) start(ln net.Listener) {
	p.service = &petService{source: p.source}
	server := &http.Server{Handler: p.service, ReadHeaderTimeout: 8 * time.Second, ReadTimeout: 10 * time.Second, WriteTimeout: 90 * time.Second, MaxHeaderBytes: 4096,
		TLSNextProto: map[string]func(*http.Server, *tls.Conn, http.Handler){}}
	server.SetKeepAlivesEnabled(false)
	done := make(chan struct{})
	p.server, p.done = server, done
	go func() { defer close(done); _ = server.Serve(ln) }()
}

func (s *petService) status() string {
	if s == nil {
		return ""
	}
	if s.delivered.Load() {
		return "delivered"
	}
	return "waiting"
}

func (p *publication) update(e event) event {
	if !p.refresh(e.State == "ready") && e.State == "ready" {
		return event{State: "retry"}
	}
	e.Pet = p.service.status()
	return e
}

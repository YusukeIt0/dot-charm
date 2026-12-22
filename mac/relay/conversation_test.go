package main

import (
	"bytes"
	"context"
	"crypto/tls"
	"crypto/x509"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/http/httptrace"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

func TestWatchDialogue(t *testing.T) {
	for _, mode := range []string{"pcm", "compact"} {
		t.Run(mode, func(t *testing.T) { watchDialogue(t, mode == "compact") })
	}
}

func watchDialogue(t *testing.T, compact bool) {
	d, e := os.MkdirTemp("", "talk-")
	if e != nil {
		t.Fatal(e)
	}
	defer os.RemoveAll(d)
	s := &petService{source: images(filepath.Join(d, "s"))}
	ln, e := net.Listen("unix", string(s.source))
	if e != nil {
		t.Fatal(e)
	}
	defer ln.Close()
	answer := "何をしよう？"
	var picture, prefixImage string
	if compact {
		// At the byte limit, the reply must retain the original framing for
		// watches with or without a separate emoji client.
		const prefix = "日中 any 🇯🇵👩‍💻👍🏽"
		answer = prefix + strings.Repeat("x", 16384-len(prefix))
		picture = strings.Repeat("f", 32)
		prefixImage = "\x00" + picture
	}
	var calls atomic.Int32
	s.voice.recognize = func(_ context.Context, b []byte) (string, error) {
		if len(b) != 32000 {
			return "", io.ErrUnexpectedEOF
		}
		calls.Add(1)
		return "こんにちは", nil
	}
	permit := make(chan struct{})
	go func() {
		c, err := ln.Accept()
		if err != nil {
			return
		}
		defer c.Close()
		var op [1]byte
		if _, e := io.ReadFull(c, op[:]); e != nil || op[0] != 'T' {
			return
		}
		c.Write([]byte{1})
		var q string
		if json.NewDecoder(c).Decode(&q) != nil || q != "こんにちは" {
			return
		}
		<-permit
		json.NewEncoder(c).Encode(prefixImage + answer)
	}()
	request := func(method, tag string, size int, paired bool) (int, string) {
		contentType := "application/octet-stream"
		body := make([]byte, size)
		if compact && method == "PUT" {
			contentType = compactType
			if size%640 == 0 {
				body = silencePacket(size / 640)
			}
		}
		r := httptest.NewRequest(method, "/v1/voice/"+tag, bytes.NewReader(body))
		r.Header.Set("Content-Type", contentType)
		if paired {
			r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{}}}}
		}
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		wantImage := ""
		if w.Code == 200 {
			wantImage = picture
		}
		if w.Header().Get(imageHeader) != wantImage {
			t.Fatal("wrong image association")
		}
		return w.Code, w.Body.String()
	}
	id := "0123456789abcdef0123456789abcdef"
	other := "0123456789abcdef0123456789abcdee"
	if n, _ := request("PUT", id, 32000, true); n != 404 {
		t.Fatal("not enabled")
	}
	s.setCapabilities(2)
	if s.status() != "" {
		t.Fatal("false Pet progress")
	}
	if n, _ := request("PUT", id, 32000, false); n != 404 {
		t.Fatal("unpaired")
	}
	for _, size := range []int{0, 6398, 32001, 960002} {
		if n, _ := request("PUT", id, size, true); n != 400 {
			t.Fatal("size", size, n)
		}
	}
	for range 2 {
		if n, _ := request("PUT", id, 32000, true); n != 202 {
			t.Fatal("submit", n)
		}
	}
	if n, _ := request("PUT", other, 32000, true); n != 409 {
		t.Fatal("busy")
	}
	if n, _ := request("GET", other, 0, true); n != 404 {
		t.Fatal("crossed turns")
	}
	wait := func(code int, text string) {
		t.Helper()
		for range 150 {
			if n, b := request("GET", id, 0, true); n == code && b == text {
				return
			}
			time.Sleep(4 * time.Millisecond)
		}
		t.Fatal("missing state", code)
	}
	wait(202, "こんにちは")
	close(permit)
	wait(200, "こんにちは\x00"+answer)
	wait(200, "こんにちは\x00"+answer)
	if calls.Load() != 1 {
		t.Fatal("duplicate")
	}
	// Retire A after a completed turn. A retry must not trigger fresh
	// recognition or replace B, even if the connection was interrupted.
	s.setCapabilities(1)
	s.setCapabilities(3)
	wait(404, "")
	if n, _ := request("PUT", id, 32000, true); n != http.StatusConflict {
		t.Fatal("retired upload was replayed")
	}
	if err := ln.Close(); err != nil {
		t.Fatal(err)
	}
	if n, _ := request("PUT", other, 32000, true); n != 202 {
		t.Fatal("new turn rejected")
	}
	for range 150 {
		if n, _ := request("GET", other, 0, true); n == 503 {
			break
		}
		time.Sleep(4 * time.Millisecond)
	}
	if n, _ := request("GET", other, 0, true); n != 503 {
		t.Fatal("missing interrupted turn")
	}
	if n, _ := request("PUT", id, 32000, true); n != http.StatusConflict {
		t.Fatal("replayed A after B")
	}
	if n, _ := request("GET", other, 0, true); n != 503 || calls.Load() != 1 {
		t.Fatal("replay affected B")
	}
	s.setCapabilities(1)
}

// Use the same server settings and client authentication as the paired watch.
// The private helper and the local Dot socket both use test data.
func TestVoiceUploadAndReplyOnOneConnection(t *testing.T) {
	t.Run("release", func(t *testing.T) { voiceRoundTrip(t, false) })
	t.Run("during capture", func(t *testing.T) { voiceRoundTrip(t, true) })
}

func voiceRoundTrip(t *testing.T, stream bool) {
	pair, _ := enrollment(t, "watch.example.ts.net")
	cfg, err := pair.TLS()
	if err != nil {
		t.Fatal(err)
	}
	cert, err := tls.X509KeyPair(pair.Client, pair.ClientKey)
	if err != nil {
		t.Fatal(err)
	}
	dir, err := os.MkdirTemp("", "voice-")
	if err != nil {
		t.Fatal(err)
	}
	defer os.RemoveAll(dir)
	p := publication{source: images(filepath.Join(dir, "dot")), worker: testWorker(t)}
	dot, err := net.Listen("unix", string(p.source))
	if err != nil {
		t.Fatal(err)
	}
	defer dot.Close()
	reply := make(chan struct{}, 1)
	go func() {
		c, err := dot.Accept()
		if err != nil {
			return
		}
		defer c.Close()
		c.SetDeadline(time.Now().Add(5 * time.Second))
		var op [1]byte
		if _, err = io.ReadFull(c, op[:]); err != nil || op[0] != 'T' {
			return
		}
		c.Write([]byte{1})
		var text string
		if json.NewDecoder(c).Decode(&text) != nil || text != "q" {
			return
		}
		select {
		case <-reply:
		case <-t.Context().Done():
			return
		}
		json.NewEncoder(c).Encode("answer")
	}()
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	p.start(tls.NewListener(ln, cfg), 2)
	defer p.close()
	if p.server.IdleTimeout <= 5*time.Minute+5*time.Second || p.server.IdleTimeout > 5*time.Minute+10*time.Second {
		t.Fatalf("idle window must cover one Pet interval with a bounded margin: %s", p.server.IdleTimeout)
	}
	client := &http.Client{Transport: &http.Transport{TLSClientConfig: &tls.Config{
		RootCAs: cfg.ClientCAs, ServerName: pair.Host, Certificates: []tls.Certificate{cert}, MaxVersion: tls.VersionTLS12,
	}}, Timeout: 4 * time.Second}
	defer client.CloseIdleConnections()
	path := "https://" + ln.Addr().String() + "/v1/voice/0123456789abcdef0123456789abcdef"
	request := func(method, wait string, data []byte, want int, body string, reuse bool) {
		t.Helper()
		req, err := http.NewRequest(method, path, bytes.NewReader(data))
		if err != nil {
			t.Fatal(err)
		}
		req.Header.Set("Content-Type", "application/octet-stream")
		req.Header.Set("X-Charm-Wait", wait)
		if stream && method == "PUT" {
			req.ContentLength = -1
			req.Header.Set("Content-Type", streamType)
			req.Trailer = http.Header{sendTrailer: {"10"}}
			packet := append([]byte{16}, data[:640]...)
			req.Body = io.NopCloser(bytes.NewReader(append(packet, bytes.Repeat([]byte{17}, 9)...)))
			req.GetBody = nil
		}
		var reused atomic.Bool
		trace := &httptrace.ClientTrace{GotConn: func(info httptrace.GotConnInfo) { reused.Store(info.Reused) }}
		res, err := client.Do(req.WithContext(httptrace.WithClientTrace(t.Context(), trace)))
		if err != nil {
			t.Fatal(err)
		}
		defer res.Body.Close()
		if method == "HEAD" && (res.Header.Get("X-Charm-Audio") != voiceFormat || res.Header.Get("X-Charm-Stream") != streamFormat) {
			t.Fatal("missing capability")
		}
		b, err := io.ReadAll(res.Body)
		if err != nil || res.StatusCode != want || string(b) != body || reused.Load() != reuse || (method != "HEAD" && res.ContentLength != int64(len(body))) {
			t.Fatalf("%s %s status %d size %d reuse %v", method, wait, res.StatusCode, len(b), reused.Load())
		}
	}
	request("HEAD", "", nil, 204, "", false)
	request("GET", "", nil, 404, "", true)
	if !stream {
		// Lose the connection after a complete batch but before the trailer.
		// No question exists yet. Release can submit the original recording.
		r, w := io.Pipe()
		req, err := http.NewRequest("PUT", path, r)
		if err != nil {
			t.Fatal(err)
		}
		req.Header.Set("Content-Type", streamType)
		req.Trailer = http.Header{sendTrailer: nil}
		go func() {
			w.Write(silencePacket(10)[2:])
			w.CloseWithError(io.ErrUnexpectedEOF)
		}()
		if res, err := client.Do(req); err == nil {
			res.Body.Close()
			t.Fatal("expected transfer failure")
		}
		request("GET", "", nil, 404, "", false)
	}
	request("PUT", "transcript", bytes.Repeat([]byte{'q'}, 6400), 202, "q", true)
	time.AfterFunc(100*time.Millisecond, func() { reply <- struct{}{} })
	request("GET", "reply", nil, 200, "q\x00answer", true)
	// A lost response is recoverable using only the same turn ID.
	client.CloseIdleConnections()
	request("GET", "transcript", nil, 200, "q\x00answer", false)
}

func TestVoiceDisconnect(t *testing.T) {
	var s speech
	s.enable(true)
	gen := s.generation
	ctx, cancel := context.WithCancel(t.Context())
	defer cancel()
	id := "0123456789abcdef0123456789abcdef"
	job := &exchange{id: id, code: 202, changed: make(chan struct{}), cancel: cancel, expiry: time.NewTimer(time.Minute)}
	s.current = job
	// Closing the request must not discard a submitted question.
	r := httptest.NewRequest("GET", "/v1/voice/"+id, nil)
	r.Header.Set("X-Charm-Wait", "transcript")
	disconnected, disconnect := context.WithCancel(t.Context())
	disconnect()
	s.respond(httptest.NewRecorder(), r.WithContext(disconnected), id, gen)
	if ctx.Err() != nil || s.current != job {
		t.Fatal("cancelled accepted question")
	}
	// Disabling voice wakes any readers and invalidates incomplete uploads.
	done := make(chan int, 1)
	go func() {
		w := httptest.NewRecorder()
		s.respond(w, r, id, gen)
		done <- w.Code
	}()
	s.enable(false)
	s.enable(true)
	select {
	case code := <-done:
		if code != 404 || ctx.Err() == nil {
			t.Fatal("old reply still visible")
		}
	case <-time.After(time.Second):
		t.Fatal("reader stranded")
	}
	if s.submit(id, gen, "", make([]byte, 6400)) != 404 {
		t.Fatal("accepted old upload")
	}
}

// Lose the first upload response after the Mac accepted it. The next TLS
// handshake stalls. Recovery must read the accepted job, not send audio again.
func TestRecoveryAfterLostResponse(t *testing.T) {
	pair, _ := enrollment(t, "watch.example.ts.net")
	cfg, err := pair.TLS()
	if err != nil {
		t.Fatal(err)
	}
	cert, err := tls.X509KeyPair(pair.Client, pair.ClientKey)
	if err != nil {
		t.Fatal(err)
	}
	dir, err := os.MkdirTemp("", "talk-")
	if err != nil {
		t.Fatal(err)
	}
	defer os.RemoveAll(dir)
	s := &petService{source: images(filepath.Join(dir, "s"))}
	dot, err := net.Listen("unix", string(s.source))
	if err != nil {
		t.Fatal(err)
	}
	defer dot.Close()
	var uploads, recognized, answered atomic.Int32
	s.voice.recognize = func(context.Context, []byte) (string, error) { recognized.Add(1); return "question", nil }
	s.setCapabilities(2)
	defer s.setCapabilities(0)
	go func() {
		for {
			c, e := dot.Accept()
			if e != nil {
				return
			}
			c.SetDeadline(time.Now().Add(3 * time.Second))
			var op [1]byte
			if _, e = io.ReadFull(c, op[:]); e == nil && op[0] == 'T' {
				c.Write([]byte{1})
				var q string
				if json.NewDecoder(c).Decode(&q) == nil && q == "question" {
					answered.Add(1)
					json.NewEncoder(c).Encode("answer")
				}
			}
			c.Close()
		}
	}()
	server := httptest.NewUnstartedServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Method == "PUT" && uploads.Add(1) == 1 {
			rec := httptest.NewRecorder()
			s.ServeHTTP(rec, r)
			if rec.Code != 202 {
				t.Error("upload not accepted")
			}
			conn, _, e := w.(http.Hijacker).Hijack()
			if e != nil {
				t.Error(e)
				return
			}
			conn.Close()
			return
		}
		s.ServeHTTP(w, r)
	}))
	server.TLS = cfg
	server.StartTLS()
	defer server.Close()
	tr := &http.Transport{TLSClientConfig: &tls.Config{RootCAs: cfg.ClientCAs, ServerName: pair.Host, Certificates: []tls.Certificate{cert}, MaxVersion: tls.VersionTLS12}}
	client := &http.Client{Transport: tr, Timeout: 3 * time.Second}
	defer client.CloseIdleConnections()
	path := "/v1/voice/0123456789abcdef0123456789abcdef"
	request := func(method, route string, want int) {
		t.Helper()
		var data []byte
		if method == "PUT" {
			data = make([]byte, 6400)
		}
		req, e := http.NewRequest(method, server.URL+route, bytes.NewReader(data))
		if e != nil {
			t.Fatal(e)
		}
		req.Header.Set("Content-Type", "application/octet-stream")
		if method == "GET" {
			req.Header.Set("X-Charm-Wait", "transcript")
		}
		res, e := client.Do(req)
		if e != nil {
			if want == 0 {
				return
			}
			t.Fatal(e)
		}
		defer res.Body.Close()
		body, e := io.ReadAll(res.Body)
		if e == nil && want == 200 && res.StatusCode == 202 && string(body) == "question" {
			follow, e := http.NewRequest("GET", server.URL+route, nil)
			if e != nil {
				t.Fatal(e)
			}
			follow.Header.Set("X-Charm-Wait", "reply")
			res, e = client.Do(follow)
			if e != nil {
				t.Fatal(e)
			}
			defer res.Body.Close()
			body, e = io.ReadAll(res.Body)
			if e != nil {
				t.Fatal(e)
			}
		}
		if e != nil || res.StatusCode != want || want == 200 && string(body) != "question\x00answer" {
			t.Fatal("unexpected recovery response", res.StatusCode)
		}
	}
	request("GET", "/v1/pet", 204)
	request("PUT", path, 0)
	stalled := tr.Clone()
	stalled.TLSHandshakeTimeout = 50 * time.Millisecond
	stalled.DialContext = func(context.Context, string, string) (net.Conn, error) {
		a, b := net.Pipe()
		t.Cleanup(func() { b.Close() })
		return a, nil
	}
	client.Transport = stalled
	request("GET", path, 0)
	client.Transport = tr
	request("GET", "/v1/pet", 204)
	request("GET", path, 200)
	if uploads.Load() != 1 || recognized.Load() != 1 || answered.Load() != 1 {
		t.Fatal("replayed audio or reply")
	}
	path = "/v1/voice/0123456789abcdef0123456789abcdee"
	request("PUT", path, 202)
	request("GET", path, 200)
	if uploads.Load() != 2 || recognized.Load() != 2 || answered.Load() != 2 {
		t.Fatal("new turn unavailable")
	}
}

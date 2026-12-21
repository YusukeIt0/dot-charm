package main

import (
	"context"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"
)

type recognizeFunc func(context.Context, []byte) (string, error)

type speech struct {
	mu        sync.Mutex
	current   *exchange
	recognize recognizeFunc
}

type exchange struct {
	id     string
	code   int
	body   string
	cancel context.CancelFunc
}

var voiceRoute = regexp.MustCompile(`^/v1/voice/([0-9a-f]{32})$`)

func (s *speech) reset() {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.current != nil {
		s.current.cancel()
		s.current = nil
	}
}

func (s *speech) serve(w http.ResponseWriter, r *http.Request, source images) {
	match := voiceRoute.FindStringSubmatch(r.RequestURI)
	w.Header().Set("Cache-Control", "no-store")
	if match == nil || r.TLS == nil || len(r.TLS.VerifiedChains) == 0 {
		w.WriteHeader(404)
		return
	}
	id := match[1]
	if r.Method == "GET" && r.ContentLength == 0 {
		s.mu.Lock()
		job := s.current
		if job == nil || job.id != id {
			s.mu.Unlock()
			w.WriteHeader(404)
			return
		}
		code, body := job.code, job.body
		s.mu.Unlock()
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Length", strconv.Itoa(len(body)))
		w.WriteHeader(code)
		io.WriteString(w, body)
		return
	}
	if r.Method != "PUT" || r.Header.Get("Content-Type") != "application/octet-stream" || len(r.TransferEncoding) != 0 || r.ContentLength < 6400 || r.ContentLength > 30*32000 || r.ContentLength%2 != 0 {
		w.WriteHeader(400)
		return
	}
	pcm := make([]byte, int(r.ContentLength))
	if _, err := io.ReadFull(r.Body, pcm); err != nil {
		clear(pcm)
		w.WriteHeader(400)
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if prev := s.current; prev != nil {
		if prev.id == id {
			clear(pcm)
			w.WriteHeader(202)
			return
		}
		if prev.code == 202 {
			clear(pcm)
			w.WriteHeader(409)
			return
		}
		prev.cancel()
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	job := &exchange{id: id, code: 202, cancel: cancel}
	s.current = job
	go s.run(ctx, source, job, pcm)
	time.AfterFunc(6*time.Minute, func() {
		s.mu.Lock()
		defer s.mu.Unlock()
		if s.current == job {
			job.cancel()
			s.current = nil
		}
	})
	w.WriteHeader(202)
}

func (s *speech) run(ctx context.Context, source images, job *exchange, pcm []byte) {
	publish := func(code int, text string) {
		s.mu.Lock()
		defer s.mu.Unlock()
		if s.current == job {
			job.code = code
			job.body = text
		}
	}
	defer job.cancel()
	ok := false
	defer func() {
		clear(pcm)
		if !ok {
			publish(503, "")
		}
	}()
	// Bind to the same local Dot connection before recognizing any speech.
	c, err := net.DialTimeout("unix", string(source), 2*time.Second)
	if err != nil {
		return
	}
	defer c.Close()
	stop := context.AfterFunc(ctx, func() { c.Close() })
	defer stop()
	c.SetDeadline(time.Now().Add(5 * time.Second))
	var ready [1]byte
	if _, err = c.Write([]byte{'T'}); err != nil {
		return
	}
	if _, err = io.ReadFull(c, ready[:]); err != nil || ready[0] != 1 || s.recognize == nil {
		return
	}
	question, err := s.recognize(ctx, pcm)
	clear(pcm)
	if err != nil || ctx.Err() != nil {
		return
	}
	question = strings.TrimSpace(question)
	if !validText(question, 4096) {
		ok = true
		publish(422, "")
		return
	}
	c.SetDeadline(time.Now().Add(200 * time.Second))
	if err = json.NewEncoder(c).Encode(question); err != nil {
		return
	}
	publish(202, question)
	var response string
	if json.NewDecoder(io.LimitReader(c, 128<<10)).Decode(&response) != nil || !validText(response, 16384) {
		return
	}
	ok = true
	publish(200, question+"\x00"+response)
}

func validText(t string, max int) bool {
	return len(t) <= max && strings.TrimSpace(t) != "" && utf8.ValidString(t) && strings.IndexByte(t, 0) < 0
}

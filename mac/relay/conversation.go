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
	mu         sync.Mutex
	current    *exchange
	enabled    bool
	generation uint64
	recognize  recognizeFunc
	// Keep only opaque IDs once the active result is replaced. Otherwise
	// a late retry of A after B would dispatch A again.
	admitted map[string]time.Time
}

type exchange struct {
	id      string
	code    int
	body    string
	image   string
	cancel  context.CancelFunc
	changed chan struct{}
	expiry  *time.Timer
}

var voiceRoute = regexp.MustCompile(`^/v1/voice/([0-9a-f]{32})$`)

// Called with the speech lock held. Wake readers without retaining a cancelled turn.
func (s *speech) discardLocked() {
	if job := s.current; job != nil {
		job.cancel()
		job.expiry.Stop()
		close(job.changed)
		s.current = nil
	}
}

func (s *speech) enable(enabled bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.enabled != enabled {
		s.generation++
		s.enabled = enabled
		s.discardLocked()
	}
}

func (s *speech) session() (uint64, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.generation, s.enabled
}

func (s *speech) serve(w http.ResponseWriter, r *http.Request, source images) {
	match := voiceRoute.FindStringSubmatch(r.RequestURI)
	w.Header().Set("Cache-Control", "no-store")
	if match == nil || r.TLS == nil || len(r.TLS.VerifiedChains) == 0 {
		w.WriteHeader(404)
		return
	}
	id := match[1]
	generation, enabled := s.session()
	if !enabled {
		w.WriteHeader(404)
		return
	}
	// Warm up mutual TLS during recording without submitting or reserving a turn.
	if r.Method == "HEAD" && r.ContentLength == 0 {
		w.Header().Set("X-Charm-Audio", voiceFormat)
		w.Header().Set("X-Charm-Stream", streamFormat)
		w.WriteHeader(http.StatusNoContent)
		return
	}
	if r.Method == "GET" && r.ContentLength == 0 {
		s.respond(w, r, id, generation)
		return
	}
	if r.Method != "PUT" || len(r.Header.Values("Content-Type")) != 1 {
		w.WriteHeader(400)
		return
	}
	pcm := readVoice(r)
	if pcm == nil {
		w.WriteHeader(400)
		return
	}
	if code := s.submit(id, generation, source, pcm); code != 202 {
		w.WriteHeader(code)
		return
	}
	if r.Header.Get("X-Charm-Wait") == "transcript" {
		s.respond(w, r, id, generation)
		return
	}
	w.WriteHeader(202)
}

func (s *speech) submit(id string, generation uint64, source images, pcm []byte) int {
	s.mu.Lock()
	defer s.mu.Unlock()
	// A slow upload may have outlived the connection that accepted it.
	if !s.enabled || s.generation != generation {
		clear(pcm)
		return 404
	}
	if prev := s.current; prev != nil {
		if prev.id == id {
			clear(pcm)
			return 202
		}
		if prev.code == 202 {
			clear(pcm)
			return 409
		}
	}
	now := time.Now()
	for key, until := range s.admitted {
		if !now.Before(until) {
			delete(s.admitted, key)
		}
	}
	if _, seen := s.admitted[id]; seen || len(s.admitted) >= 512 {
		clear(pcm)
		return http.StatusConflict
	}
	if s.admitted == nil {
		s.admitted = make(map[string]time.Time)
	}
	s.admitted[id] = now.Add(30 * time.Minute)
	s.discardLocked()
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	job := &exchange{id: id, code: 202, cancel: cancel, changed: make(chan struct{})}
	s.current = job
	job.expiry = time.AfterFunc(6*time.Minute, func() {
		s.mu.Lock()
		defer s.mu.Unlock()
		if s.current == job {
			s.discardLocked()
		}
	})
	go s.run(ctx, source, job, pcm)
	return 202
}

// Return the first available transcript on the upload connection, then wait
// for a reply on GET. A dropped response never cancels the accepted turn.
func (s *speech) respond(w http.ResponseWriter, r *http.Request, id string, generation uint64) {
	wait := r.Header.Get("X-Charm-Wait")
	s.mu.Lock()
	job := s.current
	if job == nil || job.id != id || s.generation != generation {
		s.mu.Unlock()
		w.WriteHeader(404)
		return
	}
	if job.code == 202 && ((wait == "transcript" && job.body == "") || (wait == "reply" && job.body != "")) {
		changed := job.changed
		s.mu.Unlock()
		select {
		case <-r.Context().Done():
			return
		case <-changed:
		case <-time.After(6 * time.Second): // shorter than the watch's 12-second read timeout
		}
		s.mu.Lock()
		if s.current != job {
			s.mu.Unlock()
			w.WriteHeader(404)
			return
		}
	}
	code, body, image := job.code, job.body, job.image
	s.mu.Unlock()
	if code == 202 && wait == "reply" {
		body = ""
	}
	if image != "" {
		w.Header().Set(imageHeader, image)
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Content-Length", strconv.Itoa(len(body)))
	w.WriteHeader(code)
	io.WriteString(w, body)
}

func (s *speech) run(ctx context.Context, source images, job *exchange, pcm []byte) {
	publish := func(code int, text, image string) {
		s.mu.Lock()
		defer s.mu.Unlock()
		if s.current == job {
			job.code = code
			job.body = text
			job.image = image
			close(job.changed)
			job.changed = make(chan struct{})
		}
	}
	defer job.cancel()
	ok := false
	defer func() {
		clear(pcm)
		if !ok {
			publish(503, "", "")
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
		publish(422, "", "")
		return
	}
	c.SetDeadline(time.Now().Add(200 * time.Second))
	if err = json.NewEncoder(c).Encode(question); err != nil {
		return
	}
	publish(202, question, "")
	var response string
	if json.NewDecoder(io.LimitReader(c, 128<<10)).Decode(&response) != nil {
		return
	}
	response, image := splitImage(response)
	if !validText(response, 16384) {
		return
	}
	ok = true
	publish(200, question+"\x00"+response, image)
}

func validText(t string, max int) bool {
	return len(t) <= max && strings.TrimSpace(t) != "" && utf8.ValidString(t) && strings.IndexByte(t, 0) < 0
}

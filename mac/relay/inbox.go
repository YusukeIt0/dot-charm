package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/binary"
	"io"
	"net"
	"net/http"
	"regexp"
	"strconv"
	"time"
)

const maxInboxBody = 64 + 4096 + 1 + 16384

var deliveryToken = regexp.MustCompile("^[0-9a-f]{32}$")

// The paired HTTP server authenticates the peer. Never accept a watch
// identity or a message body supplied in request headers.
func (s *petService) inbox(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Cache-Control", "no-store")
	if s.capabilities.Load()&2 == 0 || r.ContentLength != 0 || !hasWatchCertificate(r) {
		w.WriteHeader(404)
		return
	}
	cert := sha256.Sum256(r.TLS.VerifiedChains[0][0].Raw)
	query := append([]byte{'I'}, cert[:]...)
	acks := r.Header.Values("X-Charm-Received")
	switch {
	case r.Method == "GET" && len(acks) == 0:
		if !s.listening.CompareAndSwap(false, true) {
			w.WriteHeader(409)
			return
		}
		defer s.listening.Store(false)
	case r.Method == "POST" && len(acks) == 1 && deliveryToken.MatchString(acks[0]):
		query[0] = 'A'
		query = append(query, acks[0]...)
	default:
		w.WriteHeader(400)
		return
	}
	s.seen.Store(time.Now().Unix())
	c, err := net.DialTimeout("unix", string(s.source), time.Second)
	if err != nil {
		w.WriteHeader(503)
		return
	}
	defer c.Close()
	stop := context.AfterFunc(r.Context(), func() { c.Close() })
	defer stop()
	c.SetDeadline(time.Now().Add(30 * time.Second))
	if _, err = c.Write(query); err != nil {
		w.WriteHeader(503)
		return
	}
	var length [4]byte
	if _, err = io.ReadFull(c, length[:]); err != nil || binary.BigEndian.Uint32(length[:]) > maxInboxBody+imagePrefix {
		w.WriteHeader(503)
		return
	}
	body := make([]byte, binary.BigEndian.Uint32(length[:]))
	if _, err = io.ReadFull(c, body); err != nil || s.capabilities.Load()&2 == 0 || r.Context().Err() != nil {
		w.WriteHeader(503)
		return
	}
	if len(body) == 0 {
		w.WriteHeader(204)
		return
	}
	body, image := splitImage(body)
	if query[0] != 'I' || len(body) < 66 || len(body) > maxInboxBody || !deliveryToken.Match(body[:32]) || !deliveryToken.Match(body[32:64]) ||
		bytes.Count(body[64:], []byte{0}) != 1 || body[len(body)-1] == 0 {
		w.WriteHeader(503)
		return
	}
	if image != "" {
		w.Header().Set(imageHeader, image)
	}
	w.Header().Set("Content-Length", strconv.Itoa(len(body)))
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Write(body)
}

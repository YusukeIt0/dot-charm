package main

import (
	"context"
	"encoding/binary"
	"io"
	"net"
	"net/http"
	"strconv"
	"time"
)

const imageHeader = "X-Charm-Image"
const imagePrefix = 1 + 32

// Only the local socket carries the prefix. Keep the watch's existing text
// frames byte-for-byte intact, including for firmware that ignores this header.
func splitImage[T string | []byte](body T) (T, string) {
	if len(body) >= imagePrefix && body[0] == 0 {
		if token := string(body[1:imagePrefix]); deliveryToken.MatchString(token) {
			return body[imagePrefix:], token
		}
	}
	return body, ""
}

// The listener's watchpair.TLS config pins the exact paired client certificate.
func hasWatchCertificate(r *http.Request) bool {
	return r.TLS != nil && len(r.TLS.VerifiedChains) > 0 && len(r.TLS.VerifiedChains[0]) > 0 &&
		r.TLS.VerifiedChains[0][0] != nil && len(r.TLS.VerifiedChains[0][0].Raw) != 0
}

func (s *petService) image(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Cache-Control", "no-store")
	generation, enabled := s.voice.session()
	if !enabled || s.capabilities.Load()&2 == 0 || !hasWatchCertificate(r) {
		w.WriteHeader(404)
		return
	}
	tokens := r.Header.Values(imageHeader)
	if r.Method != http.MethodGet || r.ContentLength != 0 || len(tokens) != 1 || !deliveryToken.MatchString(tokens[0]) {
		w.WriteHeader(400)
		return
	}
	if !s.sendingImage.CompareAndSwap(false, true) {
		w.WriteHeader(409)
		return
	}
	defer s.sendingImage.Store(false)
	s.seen.Store(time.Now().Unix())
	data, code := s.source.picture(r.Context(), tokens[0])
	defer clear(data)
	current, enabled := s.voice.session()
	if !enabled || current != generation || r.Context().Err() != nil || s.capabilities.Load()&2 == 0 {
		w.WriteHeader(404)
		return
	}
	w.Header().Set("Content-Length", strconv.Itoa(len(data)))
	if code != 200 {
		w.WriteHeader(code)
		return
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Write(data)
}

// Buffer the complete bounded frame before committing HTTP success. No source
// URL or file metadata travels to the watch, even if the transfer fails.
func (s images) picture(ctx context.Context, token string) ([]byte, int) {
	c, err := net.DialTimeout("unix", string(s), time.Second)
	if err != nil {
		return nil, 503
	}
	defer c.Close()
	stop := context.AfterFunc(ctx, func() { c.Close() })
	defer stop()
	c.SetDeadline(time.Now().Add(5 * time.Second))
	if _, err = io.WriteString(c, "P"+token); err != nil {
		return nil, 503
	}
	var status [1]byte
	if _, err = io.ReadFull(c, status[:]); err != nil {
		return nil, 503
	}
	switch status[0] {
	case 0:
		return nil, 404
	case 1:
		return nil, 202
	case 2:
		var size [4]byte
		if _, err := io.ReadFull(c, size[:]); err != nil {
			return nil, 503
		}
		width, height := int(binary.BigEndian.Uint16(size[:2])), int(binary.BigEndian.Uint16(size[2:]))
		if width == 0 || height == 0 || width > 320 || height > 320 {
			return nil, 503
		}
		data := make([]byte, len(size)+2*width*height)
		copy(data, size[:])
		if _, err = io.ReadFull(c, data[len(size):]); err != nil {
			clear(data)
			return nil, 503
		}
		// The helper closes its per-request socket after one frame.
		if _, err = c.Read(status[:]); err != io.EOF {
			clear(data)
			return nil, 503
		}
		return data, 200
	default:
		return nil, 503
	}
}

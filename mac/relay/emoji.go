package main

import (
	"bytes"
	"io"
	"net/http"
	"strconv"
	"sync/atomic"
	"time"
)

const (
	emojiSize   = 34
	emojiPixels = emojiSize * emojiSize * 3
	emojiBatch  = 8
	emojiKey    = 35
)

// A missing renderer behaves like an older companion. The paired endpoint
// only accepts complete emoji; no transcript, font or filesystem path.
var checkEmoji func([]byte) bool
var drawEmoji func([]byte, []byte) bool
var rendering atomic.Bool

func serveEmoji(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Cache-Control", "no-store")
	if checkEmoji == nil || drawEmoji == nil {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	if r.Method != "POST" || r.ContentLength < 2 || r.ContentLength > emojiBatch*(1+emojiKey) || len(r.TransferEncoding) != 0 {
		w.WriteHeader(http.StatusBadRequest)
		return
	}
	if !rendering.CompareAndSwap(false, true) {
		w.WriteHeader(http.StatusTooManyRequests)
		return
	}
	defer rendering.Store(false)
	deadline := time.Now().Add(5 * time.Second)
	ctl := http.NewResponseController(w)
	_ = ctl.SetReadDeadline(deadline)
	defer ctl.SetReadDeadline(time.Time{})
	body := make([]byte, r.ContentLength)
	if _, err := io.ReadFull(r.Body, body); err != nil {
		w.WriteHeader(http.StatusBadRequest)
		return
	}
	var keys [][]byte
	for len(body) > 0 {
		n := int(body[0])
		if n == 0 || n > emojiKey || n >= len(body) || len(keys) >= emojiBatch || !checkEmoji(body[1:n+1]) {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		key := body[1 : n+1]
		for _, prev := range keys {
			if bytes.Equal(prev, key) {
				w.WriteHeader(http.StatusBadRequest)
				return
			}
		}
		keys = append(keys, key)
		body = body[n+1:]
	}
	// Echo each key. A zero flag is an unsupported sequence on this OS.
	var buf bytes.Buffer
	var cell [emojiPixels]byte
	for _, key := range keys {
		if r.Context().Err() != nil || time.Now().After(deadline) {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		buf.WriteByte(byte(len(key)))
		buf.Write(key)
		if drawEmoji(key, cell[:]) {
			buf.WriteByte(1)
			buf.Write(cell[:])
		} else {
			buf.WriteByte(0)
		}
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Content-Length", strconv.Itoa(buf.Len()))
	_, _ = w.Write(buf.Bytes())
}

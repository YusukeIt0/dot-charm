package main

import (
	"bytes"
	"context"
	"crypto/tls"
	"crypto/x509"
	"encoding/json"
	"io"
	"net"
	"net/http/httptest"
	"os"
	"path/filepath"
	"sync/atomic"
	"testing"
	"time"
)

func TestWatchDialogue(t *testing.T) {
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
		json.NewEncoder(c).Encode("何をしよう？")
	}()
	request := func(method, tag string, size int, paired bool) (int, string) {
		r := httptest.NewRequest(method, "/v1/voice/"+tag, bytes.NewReader(make([]byte, size)))
		r.Header.Set("Content-Type", "application/octet-stream")
		if paired {
			r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{}}}}
		}
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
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
	wait(200, "こんにちは\x00何をしよう？")
	if calls.Load() != 1 {
		t.Fatal("duplicate")
	}
	s.setCapabilities(1)
	s.setCapabilities(3)
	wait(404, "")
}

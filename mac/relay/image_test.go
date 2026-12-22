package main

import (
	"bytes"
	"crypto/tls"
	"crypto/x509"
	"io"
	"net"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"
)

func TestPairedReplyImage(t *testing.T) {
	dir, err := os.MkdirTemp("", "pic-")
	if err != nil {
		t.Fatal(err)
	}
	defer os.RemoveAll(dir)
	service := &petService{source: images(filepath.Join(dir, "p"))}
	token := strings.Repeat("a", 32)
	get := func(method, target string, body []byte, paired bool, tokens ...string) *httptest.ResponseRecorder {
		r := httptest.NewRequest(method, target, bytes.NewReader(body))
		if paired {
			r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{Raw: []byte("paired watch")}}}}
		}
		for _, id := range tokens {
			r.Header.Add(imageHeader, id)
		}
		w := httptest.NewRecorder()
		service.ServeHTTP(w, r)
		return w
	}
	request := func() *httptest.ResponseRecorder { return get("GET", "/v1/image", nil, true, token) }
	service.setCapabilities(1)
	if request().Code != 404 {
		t.Fatal("Pet alone does not authorize images")
	}
	service.setCapabilities(2)
	if get("GET", "/v1/image", nil, false, token).Code != 404 ||
		get("GET", "/v1/image?extra", nil, true, token).Code != 404 ||
		get("GET", "/v1/image", nil, true).Code != 400 ||
		get("GET", "/v1/image", nil, true, token, token).Code != 400 ||
		get("GET", "/v1/image", nil, true, strings.ToUpper(token)).Code != 400 ||
		get("GET", "/v1/image", []byte("x"), true, token).Code != 400 ||
		get("POST", "/v1/image", nil, true, token).Code != 400 {
		t.Fatal("image route accepted an invalid request")
	}
	ln, err := net.Listen("unix", string(service.source))
	if err != nil {
		t.Fatal(err)
	}
	defer ln.Close()
	// Drive requests synchronously from the socket side. The watch never gets
	// a partial frame or an image that finished after the service was disabled.
	frame := append([]byte{2, 1, 64, 1, 64}, bytes.Repeat([]byte{0x1f, 0x00}, 320*320)...)
	for _, tc := range []struct {
		data       []byte
		code       int
		disconnect bool
	}{
		{[]byte{0}, 404, false},
		{[]byte{1}, 202, false},
		{[]byte{3}, 503, false},
		{[]byte{2, 1}, 503, false},
		{[]byte{2, 0, 0, 0, 1}, 503, false},
		{[]byte{2, 0, 1, 1, 65}, 503, false},
		{[]byte{2, 0, 1, 0, 1, 0, 0, 0}, 503, false},
		{frame[:len(frame)-1], 503, false},
		{frame, 200, false},
		{[]byte{2, 0, 2, 0, 1, 1, 2, 3, 4}, 200, false},
		{frame, 404, true},
	} {
		done := make(chan *httptest.ResponseRecorder, 1)
		go func() { done <- request() }()
		ln.(*net.UnixListener).SetDeadline(time.Now().Add(3 * time.Second))
		c, err := ln.Accept()
		if err != nil {
			t.Fatal(err)
		}
		c.SetDeadline(time.Now().Add(time.Second))
		var query [33]byte
		if _, err = io.ReadFull(c, query[:]); err != nil || string(query[:]) != "P"+token {
			c.Close()
			t.Fatal("invalid image query")
		}
		if request().Code != 409 {
			c.Close()
			t.Fatal("concurrent image transfer")
		}
		if tc.disconnect {
			service.setCapabilities(1)
			service.setCapabilities(2)
		}
		_, err = c.Write(tc.data)
		c.Close()
		if err != nil {
			t.Fatal(err)
		}
		w := <-done
		if w.Code != tc.code || w.Header().Get("Cache-Control") != "no-store" || w.Header().Get(imageHeader) != "" {
			t.Fatal("image response", w.Code)
		}
		if tc.code == 200 {
			if !bytes.Equal(w.Body.Bytes(), tc.data[1:]) || w.Header().Get("Content-Length") != strconv.Itoa(len(tc.data)-1) || w.Header().Get("Content-Type") != "application/octet-stream" {
				t.Fatal("incorrect image frame")
			}
		} else if w.Body.Len() != 0 {
			t.Fatal("unexpected data")
		}
	}
}

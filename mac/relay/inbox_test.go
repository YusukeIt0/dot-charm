package main

import (
	"bytes"
	"crypto/sha256"
	"crypto/tls"
	"crypto/x509"
	"encoding/binary"
	"io"
	"net"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestPairedInbox(t *testing.T) {
	dir, err := os.MkdirTemp("", "msg-")
	if err != nil {
		t.Fatal(err)
	}
	defer os.RemoveAll(dir)
	s := &petService{source: images(filepath.Join(dir, "s"))}
	ln, err := net.Listen("unix", string(s.source))
	if err != nil {
		t.Fatal(err)
	}
	defer ln.Close()
	cert := []byte("synthetic watch")
	watch := sha256.Sum256(cert)
	token := strings.Repeat("a", 32)
	wire := token + strings.Repeat("0", 32) + "\x00新着"
	photo := strings.Repeat("f", 32)
	full := token + strings.Repeat("b", 32) + strings.Repeat("q", 4096) + "\x00" + strings.Repeat("a", 16384)
	request := func(method, ack string, paired bool) *httptest.ResponseRecorder {
		r := httptest.NewRequest(method, "/v1/inbox", nil)
		if paired {
			r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{Raw: cert}}}}
		}
		if ack != "" {
			r.Header.Set("X-Charm-Received", ack)
		}
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		return w
	}
	if request("GET", "", true).Code != 404 {
		t.Fatal("inactive")
	}
	s.setCapabilities(2)
	if request("GET", "", false).Code != 404 || request("POST", "bad", true).Code != 400 ||
		request("GET", token, true).Code != 400 {
		t.Fatal("unverified caller or invalid ack")
	}
	for _, tc := range []struct {
		op        byte
		ack, wire string
		truncated bool
		status    int
	}{
		{'I', "", wire, true, 503}, {'I', "", wire, false, 200}, {'I', "", wire, false, 200},
		{'A', token, "", false, 204}, {'I', "", "", false, 204}, {'I', "", "bad", false, 503},
		{'I', "", "\x00" + photo + full, false, 200},
		{'I', "", "\x00" + strings.ToUpper(photo) + wire, false, 503},
		{'I', "", "\x00" + photo, false, 503},
		{'I', "", full + "x", false, 503},
	} {
		done := make(chan bool, 1)
		go func() {
			c, e := ln.Accept()
			if e != nil {
				done <- false
				return
			}
			defer c.Close()
			c.SetDeadline(time.Now().Add(time.Second))
			want := append(append([]byte{tc.op}, watch[:]...), tc.ack...)
			buf := make([]byte, len(want))
			_, e = io.ReadFull(c, buf)
			done <- e == nil && bytes.Equal(buf, want)
			binary.Write(c, binary.BigEndian, uint32(len(tc.wire)))
			payload := tc.wire
			if tc.truncated {
				payload = payload[:len(payload)-1]
			}
			io.WriteString(c, payload)
		}()
		method := "GET"
		if tc.op == 'A' {
			method = "POST"
		}
		w := request(method, tc.ack, true)
		want, wantImage := wire, ""
		if tc.status == 200 && tc.wire != wire {
			want, wantImage = full, photo
		}
		if w.Code != tc.status || w.Header().Get("Cache-Control") != "no-store" || (tc.status == 200 && w.Body.String() != want) ||
			w.Header().Get(imageHeader) != wantImage {
			t.Fatal("unexpected response", w.Code)
		}
		if !<-done {
			t.Fatal("wrong certificate or receipt")
		}
	}
}

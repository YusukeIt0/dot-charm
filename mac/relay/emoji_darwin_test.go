//go:build darwin && cgo

package main

import (
	"bytes"
	"crypto/tls"
	"crypto/x509"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestPairedEmoji(t *testing.T) {
	service := &petService{}
	request := func(method string, body []byte, paired bool, expected int) []byte {
		t.Helper()
		r := httptest.NewRequest(method, "/v1/emoji", bytes.NewReader(body))
		if paired {
			r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{Raw: []byte("test")}}}}
		}
		w := httptest.NewRecorder()
		service.ServeHTTP(w, r)
		if w.Code != expected || (w.Code == 200 && w.Header().Get("Cache-Control") != "no-store") || (w.Code != 200 && w.Body.Len() != 0) {
			t.Fatal(w.Code, expected, w.Body.Len())
		}
		return w.Body.Bytes()
	}
	encode := func(s string) []byte { return append([]byte{byte(len(s))}, s...) }
	valid := encode("😊")
	request("POST", valid, false, 404)
	request("GET", valid, true, 400)
	for _, s := range []string{"", "a", "3", "©", "☀", "☀︎", "1️⃣x", "🤍🤍", "🇯", "👩‍", "👩‍家", "😇\x00", "猫", strings.Repeat("👍", 10), "\xed\xa0\x80"} {
		request("POST", encode(s), true, 400)
	}
	for _, b := range [][]byte{valid[:3], append(valid, valid...), make([]byte, emojiBatch*(emojiKey+1)+1)} {
		request("POST", b, true, 400)
	}
	rendering.Store(true)
	request("POST", valid, true, 429)
	rendering.Store(false)
	sample := []string{"😊", "🐰", "👍", "☀️", "❤️", "🎉", "🍣", "🥺", "🇯🇵", "👍🏽", "👩‍💻", "👨‍👩‍👧‍👦", "1️⃣"}
	var tooMany []byte
	for _, v := range sample[:9] {
		tooMany = append(tooMany, encode(v)...)
	}
	request("POST", tooMany, true, 400)
	start := time.Now()
	total := 0
	for first := 0; first < len(sample); first += emojiBatch {
		batch := sample[first:min(len(sample), first+emojiBatch)]
		var data []byte
		for _, s := range batch {
			data = append(data, encode(s)...)
		}
		got := request("POST", data, true, 200)
		total += len(got)
		for _, s := range batch {
			key := encode(s)
			if len(got) < len(key)+1+emojiPixels || !bytes.HasPrefix(got, key) || got[len(key)] != 1 {
				t.Fatal("unexpected render", s)
			}
			pix := got[len(key)+1 : len(key)+1+emojiPixels]
			color, visible := 0, 0
			for i := 0; i < len(pix); i += 3 {
				v := int(pix[i]) | int(pix[i+1])<<8
				r, g, b := v>>11, (v>>6)&31, v&31
				if pix[i+2] > 100 {
					visible++
					if max(r, g, b)-min(r, g, b) > 3 {
						color++
					}
				}
			}
			if color == 0 || visible < 40 {
				t.Fatal("no color or too little coverage", s, color, visible)
			}
			got = got[len(key)+1+emojiPixels:]
		}
		if len(got) != 0 {
			t.Fatal("extra bytes")
		}
	}
	t.Logf("%d samples in two local requests, %d bytes in %s", len(sample), total, time.Since(start))
}

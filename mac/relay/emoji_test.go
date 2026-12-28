//go:build (darwin || linux) && cgo

package main

import (
	"bytes"
	"crypto/tls"
	"crypto/x509"
	"net/http/httptest"
	"runtime"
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
	// Unsupported glyphs must never repeat pixels from a previous tile.
	func() {
		original := drawEmoji
		defer func() { drawEmoji = original }()
		drawEmoji = func(key, out []byte) bool {
			return bytes.Equal(key, valid[1:]) && original(key, out)
		}
		missing := encode("🐰")
		got := request("POST", append(valid, missing...), true, 200)
		offset := len(valid) + 1 + emojiPixels
		if len(got) != offset+len(missing)+1 || !bytes.Equal(got[offset:], append(missing, 0)) {
			t.Fatal("expected a single zero flag for the unsupported glyph")
		}
	}()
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
			color, visible, redMinusBlue := 0, 0, 0
			dark, light := false, false
			for i := 0; i < len(pix); i += 3 {
				v := int(pix[i]) | int(pix[i+1])<<8
				r, g, b := v>>11, (v>>6)&31, v&31
				a := int(pix[i+2])
				if max(r, b) > a>>3 || (v>>5)&63 > a>>2 {
					t.Fatal("RGB565 is not premultiplied", s)
				}
				redMinusBlue += r - b
				if pix[i+2] > 100 {
					visible++
					dark = dark || max(r, g, b) < 5
					light = light || min(r, g, b) > 22
					if max(r, g, b)-min(r, g, b) > 3 {
						color++
					}
				}
			}
			// Noto Color Emoji uses a neutral family silhouette. Preserve
			// its contrast while still requiring color on all other samples.
			family := runtime.GOOS == "linux" && s == "👨‍👩‍👧‍👦"
			if visible < 40 || (color == 0 && !(family && dark && light)) {
				t.Fatal("no color or too little coverage", s, color, visible)
			}
			if s == "❤️" && redMinusBlue <= 0 {
				t.Fatal("expected a red heart")
			}
			got = got[len(key)+1+emojiPixels:]
		}
		if len(got) != 0 {
			t.Fatal("extra bytes")
		}
	}
	t.Logf("%d samples in two local requests, %d bytes in %s", len(sample), total, time.Since(start))
}

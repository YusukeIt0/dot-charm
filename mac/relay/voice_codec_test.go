package main

import (
	"bufio"
	"bytes"
	"crypto/tls"
	"crypto/x509"
	"encoding/binary"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

// Exact frames produced by VoiceChunk on the watch, through the HTTP/1 reader.
func TestStreamCommit(t *testing.T) {
	const frame = "005\r\n\x11\x11\x11\x11\x11\r\n"
	const final = "0\r\nX-Charm-Send: 10\r\n\r\n"
	const audio = frame + frame
	request := func(body string) *http.Request {
		t.Helper()
		r, err := http.ReadRequest(bufio.NewReader(strings.NewReader(
			"PUT /v1/voice/0123456789abcdef0123456789abcdef HTTP/1.1\r\nHost: watch\r\n" +
				"Content-Type: audio/x-charm-rice16-stream-v1\r\nTransfer-Encoding: chunked\r\n" +
				"Trailer: X-Charm-Send\r\n\r\n" + body)))
		if err != nil {
			t.Fatal(err)
		}
		r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{}}}}
		return r
	}
	if !bytes.Equal(readVoice(request(audio+final)), make([]byte, 6400)) {
		t.Fatal("valid stream")
	}
	var s speech
	s.enable(true)
	defer s.enable(false)
	reject := func(body string) {
		t.Helper()
		w := httptest.NewRecorder()
		s.serve(w, request(body), "")
		if w.Code != 400 || s.current != nil {
			t.Fatal("accepted an incomplete recording")
		}
	}
	for n := 0; n < len(audio+final); n++ {
		reject((audio + final)[:n])
	}
	for _, tail := range []string{"0\r\n\r\n", "0\r\nX-Charm-Send: 11\r\n\r\n",
		"0\r\nX-Charm-Send: 10\r\nX-Charm-Send: 10\r\n\r\n", frame + final} {
		reject(audio + tail)
	}
	raw := append([]byte{16}, bytes.Repeat([]byte{23}, 640)...)
	full := bytes.Repeat(raw, 1500)
	if len(decodeBlocks(full, 1500)) != 960000 || decodeBlocks(append(full, raw...), 1501) != nil {
		t.Fatal("30 second boundary")
	}
	r := request(audio + final)
	r.Header.Set("Content-Type", compactType)
	if readVoice(r) != nil {
		t.Fatal("stream accepted as a complete upload")
	}
}

func TestStreamWaitsForRelease(t *testing.T) {
	var s speech
	s.enable(true)
	defer s.enable(false)
	reader, writer := io.Pipe()
	defer writer.Close()
	r := httptest.NewRequest("PUT", "/v1/voice/0123456789abcdef0123456789abcdef", reader)
	r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{{}}}}
	r.TransferEncoding = []string{"chunked"}
	r.Header.Set("Content-Type", streamType)
	r.Trailer = http.Header{sendTrailer: nil}
	done := make(chan int, 1)
	go func() {
		defer reader.Close()
		w := httptest.NewRecorder()
		s.serve(w, r, "")
		done <- w.Code
	}()
	if _, err := writer.Write(silencePacket(10)[2:]); err != nil {
		t.Fatal(err)
	}
	s.mu.Lock()
	started := s.current != nil
	s.mu.Unlock()
	// Disconnect and reconnect during recording. Even a complete final
	// trailer must not send this question to the next connection.
	s.enable(false)
	s.enable(true)
	r.Trailer.Set(sendTrailer, "10")
	writer.Close()
	if started || <-done != 404 || s.current != nil {
		t.Fatal("turn crossed a connection change or started early")
	}
}

func silencePacket(blocks int) []byte {
	return append(binary.LittleEndian.AppendUint16(nil, uint16(blocks)), bytes.Repeat([]byte{17}, blocks)...)
}

func TestVoiceFormat(t *testing.T) {
	// Shared with tests/voice_codec.cpp, including the padding in the last byte.
	data := append([]byte{10, 0, 0, 0xfc}, bytes.Repeat([]byte{255}, 39)...)
	data = append(data, 3)
	data = append(data, bytes.Repeat([]byte{17}, 9)...)
	expected := append(bytes.Repeat([]byte{1, 0}, 320), make([]byte, 5760)...)
	if !bytes.Equal(decodeVoice(data), expected) {
		t.Fatal("delta or bit order")
	}
	for i := 0; i < len(data); i++ {
		if decodeVoice(data[:i]) != nil {
			t.Fatal("truncated", i)
		}
	}
	data[43] |= 4
	if decodeVoice(data) != nil {
		t.Fatal("nonzero padding")
	}
	raw := append([]byte{10, 0, 16}, bytes.Repeat([]byte{0, 128, 255, 127}, 160)...)
	raw = append(raw, bytes.Repeat([]byte{17}, 9)...)
	if !bytes.Equal(decodeVoice(raw), append(bytes.Clone(raw[3:643]), make([]byte, 5760)...)) {
		t.Fatal("raw fallback")
	}
	raw[2] = 15
	if decodeVoice(raw) != nil {
		t.Fatal("unknown block")
	}
	for _, b := range [][]byte{silencePacket(9), silencePacket(1501), append(silencePacket(10), 17), append([]byte{10, 0}, make([]byte, 700)...), append([]byte{10, 0, 14}, bytes.Repeat([]byte{255}, 640)...)} {
		if decodeVoice(b) != nil {
			t.Fatal("invalid packet")
		}
	}
	read := func(kind string, data []byte, truncated bool) []byte {
		r := httptest.NewRequest("PUT", "/", bytes.NewReader(data))
		r.Header.Set("Content-Type", kind)
		if truncated {
			r.ContentLength++
		}
		return readVoice(r)
	}
	for _, n := range []int{10, 50, 1500} {
		if !bytes.Equal(read(compactType, silencePacket(n), false), make([]byte, n*640)) {
			t.Fatal("silence", n)
		}
	}
	if read(compactType, silencePacket(10), true) != nil || read("audio/unknown", make([]byte, 6400), false) != nil || len(read("application/octet-stream", make([]byte, 6400), false)) != 6400 {
		t.Fatal("bad framing")
	}
}

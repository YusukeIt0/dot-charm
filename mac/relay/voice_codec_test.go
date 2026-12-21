package main

import (
	"bytes"
	"encoding/binary"
	"net/http/httptest"
	"testing"
)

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

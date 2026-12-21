package main

import (
	"encoding/binary"
	"io"
	"net/http"
)

const voiceFormat = "rice16-v1"
const compactType = "audio/x-charm-" + voiceFormat
const blockBytes = 640

// Decode only complete 20 ms frames, bounded by the original 30 second
// recording limit. A malformed packet must never produce a partial question.
func decodeVoice(data []byte) []byte {
	if len(data) < 2 {
		return nil
	}
	blocks := int(binary.LittleEndian.Uint16(data))
	data = data[2:]
	if blocks < 10 || blocks > 1500 || len(data) < blocks || len(data)+2 >= blocks*blockBytes {
		return nil
	}
	pcm := make([]byte, blocks*blockBytes)
	for i := range blocks {
		consumed := decodeBlock(data, pcm[i*blockBytes:(i+1)*blockBytes])
		if consumed == 0 {
			clear(pcm)
			return nil
		}
		data = data[consumed:]
	}
	if len(data) != 0 {
		clear(pcm)
		return nil
	}
	return pcm
}

func decodeBlock(data, pcm []byte) int {
	if len(data) == 0 {
		return 0
	}
	k := data[0]
	data = data[1:]
	switch {
	case k == 17:
		return 1 // pre-zeroed silence
	case k == 16:
		if len(data) < blockBytes {
			return 0
		}
		copy(pcm, data[:blockBytes])
		return 1 + blockBytes
	case k > 14:
		return 0
	}
	end := min(len(data), blockBytes) * 8
	bit := 0
	sample := 0
	for i := 0; i < blockBytes; i += 2 {
		start := bit
		for bit < end && data[bit/8]&(1<<(bit%8)) == 0 {
			bit++
		}
		if bit+1+int(k) > end {
			return 0
		}
		value := (bit - start) << k
		bit++
		for j := 0; j < int(k); j++ {
			value |= int(data[bit/8]>>(bit%8)&1) << j
			bit++
		}
		sample += (value >> 1) ^ -(value & 1)
		if sample < -32768 || sample > 32767 {
			return 0
		}
		binary.LittleEndian.PutUint16(pcm[i:], uint16(sample))
	}
	if bit%8 != 0 && data[bit/8]>>(bit%8) != 0 {
		return 0
	}
	return 1 + (bit+7)/8
}

func readVoice(r *http.Request) []byte {
	length := r.ContentLength
	switch r.Header.Get("Content-Type") {
	case "application/octet-stream":
		if length < 6400 || length > 960000 || length%2 != 0 {
			return nil
		}
	case compactType:
		if length < 12 || length >= 960000 {
			return nil
		}
	default:
		return nil
	}
	body := make([]byte, int(length))
	if _, err := io.ReadFull(r.Body, body); err != nil {
		clear(body)
		return nil
	}
	if r.Header.Get("Content-Type") == "application/octet-stream" {
		return body
	}
	defer clear(body)
	return decodeVoice(body)
}

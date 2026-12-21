package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// A subprocess exercising the same private pipes without a large model.
func TestSpeechPeer(t *testing.T) {
	if len(os.Args) < 3 || os.Args[2] != "--" {
		return
	}
	cpu := os.Args[len(os.Args)-1] == "--cpu"
	for {
		var size uint32
		if binary.Read(os.Stdin, binary.LittleEndian, &size) != nil || size != 6400 {
			os.Exit(2)
		}
		pcm := make([]byte, size)
		if _, err := io.ReadFull(os.Stdin, pcm); err != nil {
			os.Exit(3)
		}
		switch pcm[0] {
		case 1:
			if !cpu {
				os.Exit(4)
			}
		case 2:
			time.Sleep(time.Minute)
		case 3:
			binary.Write(os.Stdout, binary.LittleEndian, uint32(4097))
			continue
		}
		binary.Write(os.Stdout, binary.LittleEndian, uint32(1))
		os.Stdout.Write(pcm[:1])
	}
}

func testWorker(t *testing.T) *speechWorker {
	t.Helper()
	dir := t.TempDir()
	exe, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	data := []byte("fixture")
	sha := sha256.Sum256(data)
	w := &speechWorker{binary: filepath.Join(dir, "peer"), model: filepath.Join(dir, "model"), spec: modelSpec{size: int64(len(data)), sha: hex.EncodeToString(sha[:])}}
	script := "#!/bin/sh\nexec '" + strings.ReplaceAll(exe, "'", "'\\''") + "' -test.run=^TestSpeechPeer$ -- \"$@\"\n"
	if os.WriteFile(w.binary, []byte(script), 0700) != nil || os.WriteFile(w.model, data, 0600) != nil {
		t.Fatal("fixture")
	}
	t.Cleanup(w.stop)
	return w
}

func TestSpeechConnectionLifetime(t *testing.T) {
	w := testWorker(t)
	service := &petService{worker: w}
	service.setCapabilities(1)
	if w.cmd != nil {
		t.Fatal("started before speech enabled")
	}
	service.setCapabilities(3)
	first := w.cmd
	if first == nil {
		t.Fatal("missing preloaded worker")
	}
	if err := os.WriteFile(w.model, []byte("changed"), 0600); err != nil {
		t.Fatal(err)
	}
	for _, letter := range []byte{'a', 'b'} {
		result, err := w.transcribe(t.Context(), bytes.Repeat([]byte{letter}, 6400))
		if err != nil || result != string(letter) || w.cmd != first {
			t.Fatal("worker or turn not isolated")
		}
	}
	service.setCapabilities(1)
	if w.cmd != nil || first.ProcessState == nil {
		t.Fatal("worker left running")
	}
	service.setCapabilities(3)
	if w.cmd != nil {
		t.Fatal("model not reverified")
	}
}

func TestSpeechRecovery(t *testing.T) {
	w := testWorker(t)
	pcm := make([]byte, 6400)
	pcm[0] = 1
	if _, err := w.transcribe(t.Context(), pcm); err != nil || !w.cpu {
		t.Fatal("no CPU fallback")
	}
	pcm[0] = 2
	ctx, cancel := context.WithTimeout(t.Context(), 100*time.Millisecond)
	defer cancel()
	if _, err := w.transcribe(ctx, pcm); err == nil || ctx.Err() == nil || w.cmd != nil {
		t.Fatal("did not cancel blocked worker")
	}
	pcm[0] = 3
	if _, err := w.transcribe(t.Context(), pcm); err == nil || w.cmd != nil {
		t.Fatal("oversized response")
	}
	pcm[0] = 'x'
	if got, err := w.transcribe(t.Context(), pcm); err != nil || got != "x" {
		t.Fatal("recovery")
	}
	for _, size := range []int{6398, 6401, 960002} {
		if _, err := w.transcribe(t.Context(), make([]byte, size)); err == nil {
			t.Fatal("invalid audio")
		}
	}
}

package main

import (
	"bytes"
	"context"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// Exercise the actual packaged CPU selection and the production watchdog.
// Only enable for a private fixture root containing the pinned public sample.
func TestLinuxSpeechDurations(t *testing.T) {
	root := os.Getenv("CHARM_SPEECH_TEST")
	if root == "" {
		t.Skip("optional full model check")
	}
	isolateModelHome(t, root)
	ctx, cancel := context.WithTimeout(t.Context(), 4*time.Minute)
	defer cancel()
	model, err := small.prepare(ctx, modelPaths(root), modelClient(), func(int) {})
	if err != nil {
		t.Fatal("model unavailable")
	}
	sample, err := os.ReadFile(filepath.Join(root, "test.pcm"))
	if err != nil || len(sample) < 320000 || len(sample)%2 != 0 {
		t.Fatal("expected ten or more seconds of mono 16 kHz PCM")
	}
	audio := bytes.Repeat(sample, 3)
	binary := filepath.Join(root, "test-speech", "Helpers", "charm-speech")
	t.Run("automatic", func(t *testing.T) {
		w := &speechWorker{binary: binary, model: model, spec: small}
		defer w.stop()
		w.warm()
		want := binary
		if speechAVX2 {
			want += "-avx2"
		}
		checkDurations(t, w, want, audio)
	})
	t.Run("baseline", func(t *testing.T) {
		// Only the baseline executable is present. Exercise the fallback
		// even on runners where the automatic choice is already baseline.
		path := filepath.Join(t.TempDir(), "charm-speech")
		absolute, err := filepath.Abs(binary)
		if err != nil {
			t.Fatal(err)
		}
		if err := os.Symlink(absolute, path); err != nil {
			t.Fatal(err)
		}
		w := &speechWorker{binary: path, model: model, spec: small}
		defer w.stop()
		if err := w.startLocked(true); err != nil || !w.cpu {
			t.Fatal("baseline fallback did not start")
		}
		checkDurations(t, w, path, audio)
	})
}

func checkDurations(t *testing.T, w *speechWorker, want string, audio []byte) {
	t.Helper()
	for _, seconds := range []int{3, 10, 30} {
		start := time.Now()
		text, err := w.transcribe(t.Context(), audio[:seconds*32000])
		elapsed := time.Since(start)
		if err != nil || strings.TrimSpace(text) == "" || elapsed >= 75*time.Second {
			t.Fatalf("speech unavailable after %s for %ds", elapsed, seconds)
		}
		if w.cmd == nil || w.cmd.Path != want {
			t.Fatal("unexpected speech worker")
		}
		t.Logf("worker %s, audio %ds, recognition %s", filepath.Base(w.cmd.Path), seconds, elapsed)
	}
}

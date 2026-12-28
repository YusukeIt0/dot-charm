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
	w := &speechWorker{binary: filepath.Join(root, "test-speech", "Helpers", "charm-speech"), model: model, spec: small}
	defer w.stop()
	w.warm()
	for _, seconds := range []int{3, 10, 30} {
		start := time.Now()
		text, err := w.transcribe(t.Context(), audio[:seconds*32000])
		elapsed := time.Since(start)
		if err != nil || strings.TrimSpace(text) == "" || elapsed >= 75*time.Second {
			t.Fatalf("speech unavailable after %s for %ds", elapsed, seconds)
		}
		t.Logf("worker %s, audio %ds, recognition %s", filepath.Base(w.cmd.Path), seconds, elapsed)
	}
}

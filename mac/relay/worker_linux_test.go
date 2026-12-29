package main

import (
	"runtime"
	"slices"
	"testing"
)

func TestSpeechWorkerBudget(t *testing.T) {
	// Use the harmless peer instead of a full decode. The worker does not
	// inherit the shell's BLAS or speech settings.
	t.Setenv("OPENBLAS_NUM_THREADS", "99")
	t.Setenv("CHARM_SPEECH_THREADS", "99")
	previous := runtime.GOMAXPROCS(0)
	defer runtime.GOMAXPROCS(previous)
	for _, tc := range []struct {
		procs int
		want  string
	}{{1, "1"}, {2, "2"}, {4, "4"}, {6, "6"}, {16, "6"}} {
		runtime.GOMAXPROCS(tc.procs)
		w := testWorker(t)
		if err := w.startLocked(false); err != nil {
			t.Fatal(err)
		}
		env := w.cmd.Env
		w.stop()
		want := []string{
			"PATH=/usr/bin:/bin",
			"CHARM_SPEECH_THREADS=" + tc.want,
			"OPENBLAS_NUM_THREADS=" + tc.want,
		}
		if !slices.Equal(env, want) {
			t.Errorf("unexpected helper environment for %d CPUs", tc.procs)
		}
	}
}

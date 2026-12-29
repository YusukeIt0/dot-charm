package main

import (
	"context"
	"encoding/binary"
	"io"
	"os"
	"os/exec"
	"runtime"
	"strconv"
	"strings"
	"sync"
	"time"

	"golang.org/x/sys/cpu"
)

// x/sys checks OS support for saving AVX registers as well as CPUID. The
// compiler may also emit SSE4.2 and POPCNT instructions with -mavx2.
var speechAVX2 = runtime.GOOS == "linux" && runtime.GOARCH == "amd64" &&
	cpu.X86.HasAVX && cpu.X86.HasAVX2 && cpu.X86.HasFMA && cpu.X86.HasF16C &&
	cpu.X86.HasSSE42 && cpu.X86.HasPOPCNT

// The model is shared, but each request has its own decoder state. Only one
// request can own the pipes, including while a cancelled worker is reaped.
type speechWorker struct {
	binary, model string
	spec          modelSpec
	mu            sync.Mutex
	cmd           *exec.Cmd
	in            io.WriteCloser
	out           io.ReadCloser
	cpu           bool
}

func (w *speechWorker) warm() {
	w.mu.Lock()
	defer w.mu.Unlock()
	// The child loads the model while the watch is idle. A failed start can be
	// retried on the first request without delaying the rest of setup.
	_ = w.startLocked(speechAVX2)
}

func (w *speechWorker) startLocked(avx2 bool) error {
	if w.cmd != nil {
		return nil
	}
	f := w.spec.open(w.model)
	if f == nil {
		return speechError
	}
	defer f.Close()
	if avx2 && !w.cpu {
		if w.launchLocked(w.binary+"-avx2", f) == nil {
			return nil
		}
		// A missing or unlaunchable optimized helper must not prevent speech.
		w.cpu = true
	}
	return w.launchLocked(w.binary, f)
}

func (w *speechWorker) launchLocked(binary string, model *os.File) error {
	cmd := exec.Command(binary)
	if w.cpu {
		cmd.Args = append(cmd.Args, "--cpu")
	}
	cmd.Env = []string{"PATH=/usr/bin:/bin"}
	if runtime.GOOS == "linux" {
		// Go already accounts for CPU affinity and container quotas. Sample
		// once per worker so the decoder and BLAS use the same budget.
		threads := strconv.Itoa(min(runtime.GOMAXPROCS(0), 6))
		cmd.Env = append(cmd.Env, "CHARM_SPEECH_THREADS="+threads, "OPENBLAS_NUM_THREADS="+threads)
	}
	cmd.ExtraFiles = []*os.File{model}
	in, err := cmd.StdinPipe()
	if err != nil {
		return speechError
	}
	out, err := cmd.StdoutPipe()
	if err != nil {
		in.Close()
		return speechError
	}
	if err = cmd.Start(); err != nil {
		return speechError
	}
	w.cmd, w.in, w.out = cmd, in, out
	return nil
}

func (w *speechWorker) stop() {
	w.mu.Lock()
	defer w.mu.Unlock()
	w.stopLocked()
	w.cpu = false
}

func (w *speechWorker) stopLocked() {
	if w.cmd != nil {
		w.cmd.Process.Kill()
		w.cmd.Wait()
		w.cmd, w.in, w.out = nil, nil, nil
	}
}

func (w *speechWorker) transcribe(ctx context.Context, pcm []byte) (string, error) {
	if len(pcm) < 6400 || len(pcm) > 960000 || len(pcm)%2 != 0 {
		return "", speechError
	}
	ctx, cancel := context.WithTimeout(ctx, 75*time.Second)
	defer cancel()
	w.mu.Lock()
	defer w.mu.Unlock()
	for {
		if ctx.Err() != nil || w.startLocked(speechAVX2) != nil {
			return "", speechError
		}
		proc := w.cmd.Process
		stop := context.AfterFunc(ctx, func() { proc.Kill() })
		text, err := w.exchange(pcm)
		if stop() && ctx.Err() == nil && err == nil {
			return text, nil
		}
		w.stopLocked()
		if ctx.Err() != nil || w.cpu {
			return "", speechError
		}
		// Retry a failed local recognition once on the baseline CPU worker.
		// No transcript has been sent to Dot yet.
		w.cpu = true
	}
}

func (w *speechWorker) exchange(pcm []byte) (string, error) {
	var frame [4]byte
	binary.LittleEndian.PutUint32(frame[:], uint32(len(pcm)))
	if _, err := w.in.Write(frame[:]); err != nil {
		return "", speechError
	}
	if _, err := w.in.Write(pcm); err != nil {
		return "", speechError
	}
	if _, err := io.ReadFull(w.out, frame[:]); err != nil {
		return "", speechError
	}
	n := binary.LittleEndian.Uint32(frame[:])
	if n > 4096 {
		return "", speechError
	}
	b := make([]byte, n)
	defer clear(b)
	if _, err := io.ReadFull(w.out, b); err != nil {
		return "", speechError
	}
	return strings.TrimSpace(string(b)), nil
}

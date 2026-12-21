package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"time"
)

const modelName = "ggml-small.bin"
const modelSize = 487601967
const modelSHA = "1be3a9b2063867b937e64e2ec7483364a79917e157fa98c5d94b5c1fffea987b"
const modelURL = "https://huggingface.co/ggerganov/whisper.cpp/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/ggml-small.bin"

var speechError = errors.New("speech unavailable")

type modelSpec struct {
	size int64
	sha  string
	url  string
}

var small = modelSpec{modelSize, modelSHA, modelURL}

func modelPaths(home string) []string {
	cache := filepath.Join(home, ".cache")
	repo := filepath.Join(cache, "huggingface", "hub", "models--ggerganov--whisper.cpp")
	paths := []string{
		filepath.Join(home, "Library", "Application Support", "Dot charm", "Models", modelName),
		filepath.Join(cache, "whisper", modelName), filepath.Join(cache, "whisper.cpp", modelName),
		filepath.Join(home, "Library", "Caches", "whisper.cpp", modelName),
		filepath.Join(home, "whisper.cpp", "models", modelName),
		filepath.Join(repo, "blobs", modelSHA),
	}
	if snapshots, err := os.ReadDir(filepath.Join(repo, "snapshots")); err == nil {
		for _, snap := range snapshots {
			if snap.IsDir() {
				paths = append(paths, filepath.Join(repo, "snapshots", snap.Name(), modelName))
			}
		}
	}
	// Only probe the exact model filename in standard per-app directories.
	// Never walk other apps' trees or take a dependency on a particular app.
	support := filepath.Join(home, "Library", "Application Support")
	apps, _ := os.ReadDir(support)
	for _, app := range apps {
		if !app.IsDir() || app.Name() == "Dot charm" {
			continue
		}
		for _, sub := range []string{"", ".runtime", "runtime"} {
			root := filepath.Join(support, app.Name(), sub)
			if sub != "" && !plainDir(root) {
				continue
			}
			dir := filepath.Join(root, "models")
			if !plainDir(dir) {
				continue
			}
			p := filepath.Join(dir, modelName)
			if st, err := os.Lstat(p); err == nil && st.Mode().IsRegular() {
				paths = append(paths, p)
			}
		}
	}
	return paths
}

func plainDir(path string) bool {
	st, err := os.Lstat(path)
	return err == nil && st.IsDir()
}

// Check the actual multilingual model. Never accept a file by name alone.
func (m modelSpec) open(path string) *os.File {
	st, err := os.Stat(path)
	if err != nil || !st.Mode().IsRegular() || st.Size() != m.size {
		return nil
	}
	f, err := os.Open(path)
	if err != nil {
		return nil
	}
	h := sha256.New()
	n, err := io.Copy(h, io.LimitReader(f, m.size+1))
	if err != nil || n != m.size || hex.EncodeToString(h.Sum(nil)) != m.sha {
		f.Close()
		return nil
	}
	return f
}

type progress struct {
	n, total int64
	last     int
	report   func(int)
}

func (p *progress) Write(b []byte) (int, error) {
	p.n += int64(len(b))
	percent := min(99, int(100*p.n/p.total))
	if percent > p.last {
		p.last = percent
		p.report(percent)
	}
	return len(b), nil
}

func (m modelSpec) prepare(ctx context.Context, paths []string, client *http.Client, report func(int)) (string, error) {
	for _, path := range paths {
		if f := m.open(path); f != nil {
			f.Close()
			return path, nil
		}
	}
	path := paths[0]
	dir := filepath.Dir(path)
	if os.MkdirAll(dir, 0700) != nil {
		return "", speechError
	}
	info, err := os.Lstat(dir)
	if err != nil || !info.IsDir() || info.Mode().Perm()&0077 != 0 {
		return "", speechError
	}
	for attempt := 0; ; attempt++ {
		file, err := m.download(ctx, client, path, report)
		if !errors.Is(err, interrupted) || attempt == 1 || ctx.Err() != nil {
			return file, err
		}
		select {
		case <-ctx.Done():
			return "", ctx.Err()
		case <-time.After(time.Second):
		}
	}
}

var interrupted = errors.New("model transfer interrupted")

func (m modelSpec) download(ctx context.Context, client *http.Client, path string, report func(int)) (string, error) {
	dir := filepath.Dir(path)
	report(0)
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, m.url, nil)
	if err != nil {
		return "", err
	}
	res, err := client.Do(req)
	if err != nil {
		if errors.Is(err, speechError) {
			return "", speechError
		}
		return "", interrupted
	}
	defer res.Body.Close()
	if res.StatusCode >= 500 || res.StatusCode == 408 {
		return "", interrupted
	}
	if res.StatusCode != 200 || (res.ContentLength >= 0 && res.ContentLength != m.size) {
		return "", speechError
	}
	tmp, err := os.CreateTemp(dir, ".small-*")
	if err != nil {
		return "", speechError
	}
	defer os.Remove(tmp.Name())
	h := sha256.New()
	n, err := io.Copy(io.MultiWriter(tmp, h, &progress{total: m.size, report: report}), io.LimitReader(res.Body, m.size+1))
	if err != nil || n < m.size {
		tmp.Close()
		var disk *os.PathError
		if errors.As(err, &disk) {
			return "", speechError
		}
		return "", interrupted
	}
	err = tmp.Sync()
	if tmp.Close() != nil || err != nil || ctx.Err() != nil || n != m.size || hex.EncodeToString(h.Sum(nil)) != m.sha {
		return "", speechError
	}
	if os.Rename(tmp.Name(), path) != nil {
		return "", speechError
	}
	return path, nil
}

func modelClient() *http.Client {
	return &http.Client{Timeout: 30 * time.Minute, CheckRedirect: func(r *http.Request, via []*http.Request) error {
		h := r.URL.Hostname()
		if len(via) > 6 || r.URL.Scheme != "https" || r.URL.User != nil || r.URL.Port() != "" || !(h == "huggingface.co" || strings.HasSuffix(h, ".huggingface.co") || strings.HasSuffix(h, ".hf.co")) {
			return speechError
		}
		return nil
	}}
}

func recognizer(binary, model string) recognizeFunc {
	return func(ctx context.Context, pcm []byte) (string, error) {
		f := small.open(model)
		if f == nil {
			return "", speechError
		}
		defer f.Close()
		deadline, cancel := context.WithTimeout(ctx, 75*time.Second)
		defer cancel()
		cmd := exec.CommandContext(deadline, binary)
		cmd.Env = []string{"PATH=/usr/bin:/bin"}
		cmd.ExtraFiles = []*os.File{f}
		cmd.Stdin = bytes.NewReader(pcm)
		b, err := cmd.Output()
		if err != nil || len(b) > 4096 {
			return "", speechError
		}
		return strings.TrimSpace(string(b)), nil
	}
}

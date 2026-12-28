package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

func isolateModelHome(t *testing.T, home string) {
	t.Helper()
	t.Setenv("HOME", home)
	t.Setenv("XDG_CONFIG_HOME", filepath.Join(home, ".config"))
}

func TestInstallSmall(t *testing.T) {
	data := []byte("multilingual test fixture")
	digest := sha256.Sum256(data)
	calls := 0
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { calls++; w.Write(data) }))
	defer server.Close()
	spec := modelSpec{int64(len(data)), hex.EncodeToString(digest[:]), server.URL}
	home := t.TempDir()
	isolateModelHome(t, home)
	paths := modelPaths(home)
	var reports []int
	prepare := func() (string, error) {
		return spec.prepare(context.Background(), paths, server.Client(), func(n int) { reports = append(reports, n) })
	}
	cached := paths[2]
	os.MkdirAll(filepath.Dir(cached), 0700)
	if os.WriteFile(cached, data, 0600) != nil {
		t.Fatal("cache")
	}
	if p, e := prepare(); e != nil || p != cached || len(reports) > 0 || calls > 0 {
		t.Fatal("did not skip")
	}
	os.WriteFile(cached, bytes.Repeat([]byte("X"), len(data)), 0600)
	if p, e := prepare(); e != nil || p != paths[0] || calls != 1 || len(reports) < 2 {
		t.Fatal("install")
	}
	if _, e := prepare(); e != nil || calls != 1 {
		t.Fatal("repeated download")
	}
	spec.sha = strings.Repeat("0", 64)
	if _, e := prepare(); e == nil {
		t.Fatal("checksum")
	}
	files, _ := os.ReadDir(filepath.Dir(paths[0]))
	b, _ := os.ReadFile(paths[0])
	if len(files) != 1 || !bytes.Equal(b, data) {
		t.Fatal("failed download changed files")
	}
}

func TestSpeechSample(t *testing.T) {
	root := os.Getenv("CHARM_SPEECH_TEST")
	if root == "" {
		t.Skip("optional full model check")
	}
	isolateModelHome(t, root)
	model, e := small.prepare(context.Background(), modelPaths(root), modelClient(), func(n int) {
		if n%20 == 0 {
			t.Log("download", n)
		}
	})
	if e != nil {
		t.Fatal("model installation failed")
	}
	audio, e := os.ReadFile(filepath.Join(root, "test.pcm"))
	if e != nil {
		t.Fatal("fixture missing")
	}
	worker := &speechWorker{binary: filepath.Join(root, "test-speech", "Helpers", "charm-speech"), model: model, spec: small}
	defer worker.stop()
	worker.warm()
	transcribe := worker.transcribe
	if text, e := transcribe(context.Background(), audio); e != nil || !strings.Contains(strings.ToLower(text), "country") {
		t.Fatal("reference audio recognition failed")
	}
	if text, e := transcribe(context.Background(), make([]byte, 32000)); e != nil || text != "" {
		t.Fatal("silence")
	}
	if p, e := small.prepare(context.Background(), modelPaths(root), modelClient(), func(int) { t.Fatal("re-downloaded") }); e != nil || p != model {
		t.Fatal("model reuse")
	}
}

func TestSharedSmall(t *testing.T) {
	if runtime.GOOS != "darwin" {
		t.Skip("Mac Application Support folders")
	}
	home := t.TempDir()
	isolateModelHome(t, home)
	data := []byte("test file")
	h := sha256.Sum256(data)
	spec := modelSpec{int64(len(data)), hex.EncodeToString(h[:]), "invalid"}
	support := filepath.Join(home, "Library", "Application Support")
	save := func(parts ...string) string {
		dir := filepath.Join(support, filepath.Join(parts...))
		if err := os.MkdirAll(dir, 0700); err != nil {
			t.Fatal(err)
		}
		path := filepath.Join(dir, modelName)
		if err := os.WriteFile(path, data, 0600); err != nil {
			t.Fatal(err)
		}
		return path
	}
	save("A", "backups", ".runtime", "models")
	save("B", "other")
	if err := os.Symlink(filepath.Join(support, "B", "other"), filepath.Join(support, "B", "models")); err != nil {
		t.Fatal(err)
	}
	for _, sub := range []string{".runtime", "runtime", ""} {
		want := save("Sample App", sub, "models")
		got, err := spec.prepare(t.Context(), modelPaths(home), nil, func(int) { t.Fatal("unexpected download") })
		if err != nil || got != want {
			t.Fatal("missed the app model or used backup/link")
		}
		if err := os.WriteFile(want, bytes.Repeat([]byte("x"), len(data)), 0600); err != nil {
			t.Fatal(err)
		}
	}
	if _, err := os.Stat(filepath.Dir(modelPaths(home)[0])); !os.IsNotExist(err) {
		t.Fatal("created a duplicate model folder")
	}
}

func TestLinuxSmall(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("Linux configuration and cache paths")
	}
	home := t.TempDir()
	isolateModelHome(t, home)
	cache := filepath.Join(home, ".cache", "whisper", modelName)
	data := []byte("cached model")
	if err := os.MkdirAll(filepath.Dir(cache), 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(cache, data, 0600); err != nil {
		t.Fatal(err)
	}
	h := sha256.Sum256(data)
	spec := modelSpec{int64(len(data)), hex.EncodeToString(h[:]), "invalid"}
	for _, custom := range []string{"", t.TempDir()} {
		t.Setenv("XDG_CONFIG_HOME", custom)
		base := custom
		if base == "" {
			base = filepath.Join(home, ".config")
		}
		paths := modelPaths(home)
		if len(paths) == 0 || paths[0] != filepath.Join(base, "Dot charm", "Models", modelName) {
			t.Fatal("unexpected download location", paths)
		}
		for _, path := range paths {
			if strings.HasPrefix(path, filepath.Join(home, "Library")+"/") {
				t.Fatal("probed a Mac folder")
			}
		}
		got, err := spec.prepare(t.Context(), paths, nil, func(int) { t.Fatal("unexpected download") })
		if err != nil || got != cache {
			t.Fatal("did not reuse the verified Whisper cache")
		}
		if _, err := os.Stat(filepath.Dir(paths[0])); !os.IsNotExist(err) {
			t.Fatal("created a duplicate model folder")
		}
	}
	t.Setenv("XDG_CONFIG_HOME", "relative")
	if _, err := spec.prepare(t.Context(), modelPaths(home), nil, func(int) { t.Fatal("unexpected download") }); err == nil {
		t.Fatal("accepted a relative configuration directory")
	}
}

func TestInterruptedSmall(t *testing.T) {
	data := []byte("sample")
	h := sha256.Sum256(data)
	calls := 0
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		calls++
		if calls == 1 {
			w.Header().Set("Content-Length", "6")
			w.Write(data[:2])
			return
		}
		w.Write(data)
	}))
	defer srv.Close()
	spec := modelSpec{int64(len(data)), hex.EncodeToString(h[:]), srv.URL}
	home := t.TempDir()
	isolateModelHome(t, home)
	paths := modelPaths(home)
	got, err := spec.prepare(t.Context(), paths, srv.Client(), func(int) {})
	if err != nil || got != paths[0] || calls != 2 {
		t.Fatal("retry")
	}
	files, _ := os.ReadDir(filepath.Dir(got))
	if len(files) != 1 {
		t.Fatal("partial file left behind")
	}
}

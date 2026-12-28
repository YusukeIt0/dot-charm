package main

import (
	"path/filepath"
	"runtime"
	"testing"
)

func TestHostRoot(t *testing.T) {
	home := t.TempDir()
	t.Setenv("HOME", home)
	for _, custom := range []string{"", filepath.Join(home, "custom")} {
		t.Setenv("XDG_CONFIG_HOME", custom)
		want := custom
		if runtime.GOOS == "darwin" {
			want = filepath.Join(home, "Library", "Application Support")
		} else if want == "" {
			want = filepath.Join(home, ".config")
		}
		root, err := hostRoot()
		if err != nil || root != filepath.Join(want, "Dot charm") {
			t.Fatal("unexpected Dot root", root, err)
		}
	}
}

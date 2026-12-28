package hostpaths

import (
	"path/filepath"
	"runtime"
	"testing"
)

func TestHostPaths(t *testing.T) {
	home := t.TempDir()
	t.Setenv("HOME", home)
	for _, custom := range []string{"", filepath.Join(home, "custom")} {
		t.Setenv("XDG_CONFIG_HOME", custom)
		base := custom
		if runtime.GOOS == "darwin" {
			base = filepath.Join(home, "Library", "Application Support")
		} else if base == "" {
			base = filepath.Join(home, ".config")
		}
		p, err := Current()
		if err != nil || p.Network != filepath.Join(base, "Dot charm", "Network") ||
			p.Recovery != filepath.Join(base, "Dot charm", "Recovery", "USB") {
			t.Fatal("unexpected host paths", p, err)
		}
	}
}

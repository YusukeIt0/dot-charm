// Package hostpaths keeps pairing and USB recovery under the same user root.
package hostpaths

import (
	"errors"
	"os"
	"path/filepath"
)

type Paths struct{ Network, Recovery string }

func Current() (Paths, error) {
	dir, err := os.UserConfigDir()
	if err != nil || !filepath.IsAbs(dir) {
		return Paths{}, errors.New("invalid configuration directory")
	}
	root := filepath.Join(dir, "Dot charm")
	return Paths{filepath.Join(root, "Network"), filepath.Join(root, "Recovery", "USB")}, nil
}

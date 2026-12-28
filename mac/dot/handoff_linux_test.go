package main

import (
	"bytes"
	"crypto/sha256"
	"io"
	"net"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

// Exercise an actual private socket under the same custom XDG root as the relay.
// The selected Pet changes in memory without opening a second listener.
func TestLinuxPetHandoff(t *testing.T) {
	dir, err := os.MkdirTemp("/tmp", "charm-")
	if err != nil {
		t.Fatal(err)
	}
	defer os.RemoveAll(dir)
	t.Setenv("XDG_CONFIG_HOME", dir)
	root, err := hostRoot()
	if err != nil {
		t.Fatal(err)
	}
	f := fake(t)
	f.subscribe()
	socket := filepath.Join(root, "Network", "pet.sock")
	if err := f.share(t.Context(), socket); err != nil {
		t.Fatal(err)
	}
	if err := f.share(t.Context(), socket); err == nil {
		t.Fatal("replaced an active listener")
	}
	for _, color := range []byte{41, 84} {
		pixels := bytes.Repeat([]byte{color}, pet.Size)
		if err := f.update(func(*state) error {
			f.atlas = pixels
			return nil
		}); err != nil {
			t.Fatal(err)
		}
		c, err := net.DialTimeout("unix", filepath.Join(dir, "Dot charm", "Network", "pet.sock"), time.Second)
		if err != nil {
			t.Fatal(err)
		}
		c.SetDeadline(time.Now().Add(5 * time.Second))
		_, err = c.Write([]byte{'G'})
		data, readErr := io.ReadAll(c)
		c.Close()
		sum := sha256.Sum256(pixels)
		if err != nil || readErr != nil || !bytes.Equal(data, append(sum[:], pixels...)) {
			t.Fatal("incorrect Pet or incomplete delivery")
		}
	}
}

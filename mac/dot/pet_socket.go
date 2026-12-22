package main

import (
	"context"
	"crypto/sha256"
	"io"
	"net"
	"os"
	"path/filepath"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

// A user-only Unix socket keeps artwork off disk and out of the status pipe.
// A one-byte probe lets the relay close its listener when there is no Pet.
func (b *bridge) share(ctx context.Context, path string) error {
	if err := os.MkdirAll(filepath.Dir(path), 0700); err != nil {
		return rejected
	}
	fi, err := os.Lstat(filepath.Dir(path))
	if err != nil || !fi.IsDir() || fi.Mode().Perm()&0077 != 0 {
		return rejected
	}
	if st, e := os.Lstat(path); e == nil {
		if st.Mode()&os.ModeSocket == 0 {
			return rejected
		}
		if c, e := net.DialTimeout("unix", path, time.Second); e == nil {
			c.Close()
			return rejected
		}
		if os.Remove(path) != nil {
			return rejected
		}
	}
	ln, err := net.Listen("unix", path)
	if err != nil {
		return rejected
	}
	go func() { <-ctx.Done(); ln.Close() }()
	go func() {
		for {
			c, e := ln.Accept()
			if e != nil {
				return
			}
			go b.servePet(c)
		}
	}()
	return nil
}
func (b *bridge) servePet(c net.Conn) {
	defer c.Close()
	c.SetDeadline(time.Now().Add(5 * time.Second))
	var op [1]byte
	if _, e := io.ReadFull(c, op[:]); e != nil {
		return
	}
	if op[0] == 'I' || op[0] == 'A' {
		b.serveInbox(c, op[0] == 'A')
		return
	}
	if op[0] == 'P' {
		b.servePicture(c)
		return
	}
	if op[0] == 'T' {
		b.serveQuestion(c)
		return
	}
	var saved []byte
	switch op[0] {
	case 'M':
		saved = make([]byte, 32)
		if _, err := io.ReadFull(c, saved); err != nil {
			return
		}
	case '?', 'G':
	default:
		return
	}
	var flags byte
	var pixels []byte
	if b.update(func(s *state) error {
		pixels = s.Atlas
		if op[0] != '?' && len(pixels) == pet.Size {
			b.observeFace(saved)
		}
		if b.chat.session != "" {
			flags |= 2
		}
		return nil
	}) != nil {
		return
	}
	if len(pixels) == pet.Size {
		flags |= 1
	}
	if flags == 0 {
		return
	}
	if op[0] == '?' {
		c.Write([]byte{flags})
		return
	}
	if flags&1 == 0 {
		return
	}
	sum := sha256.Sum256(pixels)
	if _, e := c.Write(sum[:]); e == nil {
		c.Write(pixels)
	}
}

package main

import (
	"bytes"
	"crypto/sha256"
	"io"
	"net"
	"testing"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

func TestLocalWatchHandoff(t *testing.T) {
	f := fake(t)
	f.subscribe()
	request := func(op byte) []byte {
		t.Helper()
		c, s := net.Pipe()
		go f.servePet(s)
		defer c.Close()
		c.SetDeadline(time.Now().Add(2 * time.Second))
		if _, e := c.Write([]byte{op}); e != nil {
			t.Fatal(e)
		}
		data, e := io.ReadAll(c)
		if e != nil {
			t.Fatal(e)
		}
		return data
	}
	if len(request('?')) != 0 || len(request('G')) != 0 {
		t.Fatal("no Pet")
	}
	f.atlas = bytes.Repeat([]byte{55}, pet.Size)
	sum := sha256.Sum256(f.atlas)
	if !bytes.Equal(request('?'), []byte{1}) || !bytes.Equal(request('G'), append(sum[:], f.atlas...)) {
		t.Fatal("private handoff")
	}
	if len(request('!')) != 0 {
		t.Fatal("unexpected operation")
	}
	f.nowAt = f.nowAt.Add(25 * time.Hour)
	if len(request('G')) != 0 || f.atlas != nil {
		t.Fatal("expired access")
	}
}

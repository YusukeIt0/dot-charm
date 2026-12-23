package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"os"
	"path/filepath"
	"regexp"
)

var scratchName = regexp.MustCompile(`^\.(work|backup)-[0-9]+$`)

// The recovery journal contains a sector-aligned write set followed by the
// private pre-write snapshot. A pending journal always takes priority over
// another install. Recovery never writes the user's settings or history.
type history struct{ base string }

func (h history) pending() bool {
	_, e := os.Lstat(h.base + ".pending")
	return !os.IsNotExist(e)
}
func allowed(addr, size int) bool {
	if size <= 0 || size%4096 != 0 {
		return false
	}
	switch addr {
	case appAt:
		return size <= appSize
	case fontAt:
		// A pending recovery from an older installer may cover the former font tail.
		return size <= emojiAt-fontAt
	case selectorAt:
		return size == selectorSize
	case tableAt:
		return size == 4096
	case 0:
		return size <= tableAt
	}
	return false
}
func (h history) save(snapshot []byte, p plan) error {
	if len(snapshot) != flashSize || len(p.writes) == 0 || len(p.writes) > 5 || h.pending() {
		return errUnsafe
	}
	header := make([]byte, 1+8*len(p.writes))
	header[0] = byte(len(p.writes))
	for i, b := range p.writes {
		length := rounded(len(b.data))
		if !allowed(b.offset, length) || (b.offset == fontAt && length > imageAt-fontAt) {
			return errUnsafe
		}
		binary.LittleEndian.PutUint32(header[1+8*i:], uint32(b.offset))
		binary.LittleEndian.PutUint32(header[5+8*i:], uint32(length))
	}
	contents := append(header, snapshot...)
	sum := sha256.Sum256(contents)
	file, e := os.CreateTemp(filepath.Dir(h.base), ".backup-")
	if e != nil {
		return e
	}
	defer os.Remove(file.Name())
	defer file.Close()
	if _, e = file.Write(append(contents, sum[:]...)); e != nil {
		return e
	}
	if e = file.Sync(); e != nil {
		return e
	}
	if e = file.Close(); e != nil {
		return e
	}
	if _, e = readBackup(file.Name()); e != nil {
		return e
	}
	return os.Rename(file.Name(), h.base+".pending")
}
func readBackup(path string) ([]block, error) {
	st, e := os.Lstat(path)
	if e != nil || !st.Mode().IsRegular() || st.Size() > flashSize+73 || st.Mode().Perm()&0077 != 0 {
		return nil, errUnsafe
	}
	b, e := os.ReadFile(path)
	if e != nil || len(b) < flashSize+41 || b[0] < 1 || b[0] > 5 {
		return nil, errUnsafe
	}
	start := 1 + 8*int(b[0])
	if len(b) != start+flashSize+32 {
		return nil, errUnsafe
	}
	sum := sha256.Sum256(b[:start+flashSize])
	if !bytes.Equal(sum[:], b[start+flashSize:]) {
		return nil, errUnsafe
	}
	var out []block
	for i := 1; i < start; i += 8 {
		addr, n := int(binary.LittleEndian.Uint32(b[i:])), int(binary.LittleEndian.Uint32(b[i+4:]))
		if !allowed(addr, n) {
			return nil, errUnsafe
		}
		out = append(out, block{addr, b[start+addr : start+addr+n]})
	}
	return out, nil
}
func (h history) commit() error { return os.Rename(h.base+".pending", h.base+".previous") }
func (h history) restore(d transport) error {
	blocks, e := readBackup(h.base + ".pending")
	if e != nil {
		return e
	}
	for _, b := range blocks {
		if e = d.write(b); e != nil {
			return e
		}
	}
	return h.commit()
}

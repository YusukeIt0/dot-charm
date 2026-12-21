// The USB helper only supports the dedicated 16 MiB StopWatch layout.
package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"os"
	"path/filepath"
)

const (
	flashSize   = 16 << 20
	tableAt     = 0x8000
	fontAt      = 0x10000
	historyAt   = 0x9a0000
	settingsAt  = 0x9d0000
	appAt       = 0xa10000
	appSize     = 0x3e0000
	atlasSize   = 13 * 192 * 208 * 2
	marker      = "DotCharm/Atlas1:"
	tableDigest = "6111aac80f807e919a83688c2896e5a4b0bb647b16c968c7ea6381d3dcbc4d08"
	// Only the immutable factory app and table, never a device's data partitions.
	factoryTable = "bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce"
	factoryImage = "5dd2857630a14efd75e805ac62e0ce89436f47b82c29327bd2857f805a0abc09"
)

func digest(p []byte) string { return fmt.Sprintf("%x", sha256.Sum256(p)) }
func erased(p []byte) bool   { return len(p) > 0 && bytes.Count(p, []byte{255}) == len(p) }

type firmware struct{ loader, table, font, app []byte }
type block struct {
	offset int
	data   []byte
}
type plan struct {
	action string
	writes []block
	pet    bool
}

func loadFirmware(dir string) (firmware, error) {
	var f firmware
	for name, dest := range map[string]*[]byte{"bootloader": &f.loader, "partitions": &f.table, "font": &f.font, "firmware": &f.app} {
		b, e := os.ReadFile(filepath.Join(dir, name+".bin"))
		if e != nil {
			return f, e
		}
		*dest = b
	}
	if digest(f.table) != tableDigest || len(f.loader) > tableAt || len(f.app) > appSize ||
		len(f.font) < 17 || len(f.font) > historyAt-fontAt || !bytes.Contains(f.app, f.font[:16]) ||
		!bytes.HasPrefix(f.loader, []byte{0xe9, 3, 2, 0x4f}) {
		return f, errUnsafe
	}
	sum := sha256.Sum256(f.font[16:])
	_, loaderOK := image(f.loader, false)
	app, appOK := image(f.app, false)
	slot := bytes.Index(app, []byte(marker))
	if !bytes.Equal(f.font[:16], sum[:16]) || !loaderOK || !appOK || len(app) != len(f.app) ||
		slot < 0 || bytes.Count(app, []byte(marker)) != 1 ||
		!bytes.HasPrefix(app[slot+len(marker):], make([]byte, 4+atlasSize)) {
		return f, errUnsafe
	}
	return f, nil
}

// Parse a plain ESP32-S3 image. Only the bundled, unsigned template is ever
// finalized. Hardware with secure boot or flash encryption is not supported.
func image(b []byte, finalize bool) ([]byte, bool) {
	if len(b) < 24 || b[0] != 0xe9 || b[1] < 1 || b[1] > 16 || binary.LittleEndian.Uint16(b[12:]) != 9 || b[23] != 1 {
		return nil, false
	}
	end := 24
	check := byte(0xef)
	for n := 0; n < int(b[1]); n++ {
		if end+8 > len(b) {
			return nil, false
		}
		size := int(binary.LittleEndian.Uint32(b[end+4:]))
		end += 8
		if size > len(b)-end {
			return nil, false
		}
		for _, v := range b[end : end+size] {
			check ^= v
		}
		end += size
	}
	end = (end/16 + 1) * 16
	if end+32 > len(b) {
		return nil, false
	}
	if finalize {
		b[end-1] = check
	}
	sum := sha256.Sum256(b[:end])
	if finalize {
		copy(b[end:], sum[:])
	}
	return b[:end+32], b[end-1] == check && bytes.Equal(b[end:end+32], sum[:])
}

func artwork(app []byte) ([]byte, bool) {
	if !bytes.Contains(app, []byte("charm: ready board=")) || !bytes.Contains(app, []byte("charm: history=")) {
		return nil, false
	}
	if i := bytes.Index(app, []byte(marker)); i >= 0 {
		i += len(marker)
		if i+4 > len(app) || bytes.Count(app, []byte(marker)) != 1 {
			return nil, false
		}
		n := int(binary.LittleEndian.Uint32(app[i:]))
		if n == 0 {
			return nil, true
		}
		if n != atlasSize || i+4+n > len(app)-32 {
			return nil, false
		}
		return app[i+4 : i+4+n], true
	}
	// Pre-slot builds place the atlas between two fixed sections of rodata.
	// Accept only the known boundaries and never guess at a custom asset.
	const pos = 5060
	for _, n := range []int{atlasSize, 0} {
		if pos+n+64 > len(app) {
			continue
		}
		edges := append(bytes.Clone(app[pos-64:pos]), app[pos+n:pos+n+64]...)
		if digest(edges) == "66ff80b1884b9e39b85bdc30b20c81f5b8876a720bc7f3a19b6510832d9d33c7" {
			return app[pos : pos+n], true
		}
	}
	return nil, false
}
func (f firmware) personalize(pet []byte) ([]byte, error) {
	if len(pet) == 0 {
		return f.app, nil
	}
	app := bytes.Clone(f.app)
	i := bytes.Index(app, []byte(marker))
	if i < 0 || len(pet) != atlasSize || i+len(marker)+4+atlasSize > len(app)-32 {
		return nil, errUnsafe
	}
	i += len(marker)
	binary.LittleEndian.PutUint32(app[i:], atlasSize)
	copy(app[i+4:], pet)
	out, ok := image(app, true)
	if !ok || len(out) != len(app) {
		return nil, errUnsafe
	}
	return out, nil
}

func (f firmware) decide(b []byte) (plan, error) {
	if len(b) != flashSize {
		return plan{}, errUnsafe
	}
	switch digest(b[tableAt : tableAt+3072]) {
	case tableDigest:
		next, pet, e := f.upgrade(b[appAt : appAt+appSize])
		if e != nil {
			return plan{}, e
		}
		p := plan{action: "update", pet: pet}
		if !bytes.HasPrefix(b[appAt:], next) {
			p.writes = append(p.writes, block{appAt, next})
		}
		if !bytes.HasPrefix(b[fontAt:], f.font) {
			p.writes = append(p.writes, block{fontAt, f.font})
		}
		if len(p.writes) == 0 {
			p.action = "current"
		}
		return p, nil
	case factoryTable:
		app, ok := image(b[fontAt:0x650000], false)
		if !ok || digest(app) != factoryImage || !erased(b[0x650000:0x9e0000]) ||
			!erased(b[appAt:appAt+rounded(len(f.app))]) {
			return plan{}, errUnsafe
		}
		return plan{action: "install", writes: []block{{appAt, f.app}, {fontAt, f.font}, {tableAt, f.table}}}, nil
	default:
		if !erased(b) {
			return plan{}, errUnsafe
		}
		// A fully blank chip has no board signature. Require a separate C152 confirmation.
		return plan{action: "blank", writes: []block{{appAt, f.app}, {fontAt, f.font}, {0, f.loader}, {tableAt, f.table}}}, nil
	}
}
func rounded(n int) int { return (n + 4095) &^ 4095 }

func (f firmware) upgrade(partition []byte) ([]byte, bool, error) {
	app, ok := image(partition, false)
	if !ok {
		return nil, false, errUnsafe
	}
	pet, ok := artwork(app)
	if !ok {
		return nil, false, errUnsafe
	}
	next, err := f.personalize(pet)
	return next, len(pet) > 0, err
}

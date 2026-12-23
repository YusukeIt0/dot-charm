// The USB helper only supports the dedicated 16 MiB StopWatch layout.
package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"os"
	"path/filepath"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/watchpair"
)

const (
	flashSize    = 16 << 20
	tableAt      = 0x8000
	fontAt       = 0x10000
	emojiAt      = 0x850000
	imageAt      = emojiAt - 7*8192
	historyAt    = 0x9a0000
	settingsAt   = 0x9d0000
	appAt        = 0xa10000
	appSize      = 0x3e0000
	cacheAt      = 0xe00000
	atlasSize    = 13 * 192 * 208 * 2
	marker       = "DotCharm/Atlas1:"
	localeMarker = "DotCharm/Locale:"
	tableDigest  = "10ef7e4fcc5b20c6dd64fce9f0045f89caf733abefb62417d9dc90e37eb31ceb"
	oldTable     = "6111aac80f807e919a83688c2896e5a4b0bb647b16c968c7ea6381d3dcbc4d08"
	// Only the immutable factory app and table, never a device's data partitions.
	factoryTable = "bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce"
	factoryImage = "5dd2857630a14efd75e805ac62e0ce89436f47b82c29327bd2857f805a0abc09"
)

func digest(p []byte) string { return fmt.Sprintf("%x", sha256.Sum256(p)) }
func erased(p []byte) bool   { return len(p) > 0 && bytes.Count(p, []byte{255}) == len(p) }

type firmware struct {
	loader, table, font, app []byte
	network                  string
	wireless                 *wirelessBundle
}
type block struct {
	offset int
	data   []byte
}
type plan struct {
	action string
	writes []block
	pet    bool
}

// Indices match the on-device label table in tools/prepare.py.
var languages = [...]string{"ja", "en", "ko", "zh-Hant", "zh-Hans", "fr", "de", "it", "es"}

func languageIndex(tag string) uint32 {
	for i, name := range languages {
		if tag == name {
			return uint32(i)
		}
	}
	return 1 // English
}

// Older images have no language slot. Their implicit language was Japanese.
func languageSlot(app []byte) (int, uint32, error) {
	i := bytes.Index(app, []byte(localeMarker))
	if i < 0 {
		return -1, 0, nil
	}
	at := i + len(localeMarker)
	if bytes.Count(app, []byte(localeMarker)) != 1 || at+4 != bytes.Index(app, []byte(marker)) {
		return -1, 0, errUnsafe
	}
	value := binary.LittleEndian.Uint32(app[at:])
	if value >= uint32(len(languages)) {
		return -1, 0, errUnsafe
	}
	return at, value, nil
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
	slotBytes, slotErr := pairSlot(f.app)
	if slotErr != nil || len(slotBytes) != watchpair.Size || !blankSlot(slotBytes) {
		return f, errUnsafe
	}
	if digest(f.table) != tableDigest || len(f.loader) > tableAt || len(f.app) > appSize ||
		len(f.font) < 17 || len(f.font) > imageAt-fontAt || !bytes.Contains(f.app, f.font[:16]) ||
		!bytes.HasPrefix(f.loader, []byte{0xe9, 3, 2, 0x4f}) {
		return f, errUnsafe
	}
	sum := sha256.Sum256(f.font[16:])
	_, loaderOK := image(f.loader, false)
	app, appOK := image(f.app, false)
	slot := bytes.Index(app, []byte(marker))
	localeAt, language, localeErr := languageSlot(app)
	if !bytes.Equal(f.font[:16], sum[:16]) || !loaderOK || !appOK || len(app) != len(f.app) ||
		localeErr != nil || localeAt < 0 || language != languageIndex("en") ||
		slot < 0 || bytes.Count(app, []byte(marker)) != 1 ||
		!bytes.HasPrefix(app[slot+len(marker):], make([]byte, 4+atlasSize)) {
		return f, errUnsafe
	}
	err := f.loadWireless(dir)
	return f, err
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
func (f firmware) personalize(pet []byte, language uint32) ([]byte, error) {
	at, current, err := languageSlot(f.app)
	if err != nil || at < 0 || language >= uint32(len(languages)) {
		return nil, errUnsafe
	}
	if len(pet) == 0 && current == language {
		return f.app, nil
	}
	app := bytes.Clone(f.app)
	binary.LittleEndian.PutUint32(app[at:], language)
	if len(pet) > 0 {
		i := at + 4 + len(marker)
		if len(pet) != atlasSize || i+4+atlasSize > len(app)-32 {
			return nil, errUnsafe
		}
		binary.LittleEndian.PutUint32(app[i:], atlasSize)
		copy(app[i+4:], pet)
	}
	out, ok := image(app, true)
	if !ok || len(out) != len(app) {
		return nil, errUnsafe
	}
	return out, nil
}

func (f firmware) decide(b []byte, language string) (plan, error) {
	if len(b) != flashSize {
		return plan{}, errUnsafe
	}
	table := digest(b[tableAt : tableAt+3072])
	switch table {
	case tableDigest, oldTable:
		if table == oldTable && !cacheSpaceFree(b) {
			return plan{}, errUnsafe
		}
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
		if table == oldTable {
			p.writes = append(p.writes, block{tableAt, f.table})
		}
		if len(p.writes) == 0 {
			p.action = "current"
		}
		return p, nil
	case factoryTable:
		app, ok := image(b[fontAt:0x650000], false)
		if !ok || digest(app) != factoryImage || !erased(b[0x650000:0x9e0000]) ||
			!erased(b[appAt:appAt+rounded(len(f.app))]) || !cacheSpaceFree(b) {
			return plan{}, errUnsafe
		}
		return f.firstInstall(false, language)
	default:
		if !erased(b) {
			return plan{}, errUnsafe
		}
		// A fully blank chip has no board signature. Require a separate C152 confirmation.
		return f.firstInstall(true, language)
	}
}

func (f firmware) firstInstall(blank bool, language string) (plan, error) {
	app, err := f.personalize(nil, languageIndex(language))
	if err != nil {
		return plan{}, err
	}
	p := plan{action: "install", writes: []block{{appAt, app}, {fontAt, f.font}}}
	if blank {
		p.action = "blank"
		p.writes = append(p.writes, block{0, f.loader})
	}
	p.writes = append(p.writes, block{tableAt, f.table})
	return p, nil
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
	_, language, err := languageSlot(app)
	if err != nil {
		return nil, false, err
	}
	next, err := f.personalize(pet, language)
	if err != nil {
		return nil, false, err
	}
	prev, e := pairSlot(app)
	if e != nil {
		return nil, false, e
	}
	if !blankSlot(prev) {
		next, e = pairedImage(next, prev)
	}
	return next, len(pet) > 0, e
}

const pairMarker = "DotCharm/Pair1:"

func pairSlot(app []byte) ([]byte, error) {
	i := bytes.Index(app, []byte(pairMarker))
	if i < 0 {
		return nil, nil
	}
	at := i + len(pairMarker)
	if bytes.Count(app, []byte(pairMarker)) != 1 || at+watchpair.Size > len(app)-32 {
		return nil, errUnsafe
	}
	return app[at : at+watchpair.Size], nil
}
func blankSlot(b []byte) bool { return bytes.Count(b, []byte{0}) == len(b) }
func pairedImage(app, slot []byte) ([]byte, error) {
	out := bytes.Clone(app)
	dest, e := pairSlot(out)
	if e != nil || len(dest) != watchpair.Size || len(slot) != watchpair.Size || (!blankSlot(dest) && !bytes.Equal(dest, slot)) {
		return nil, errUnsafe
	}
	copy(dest, slot)
	next, ok := image(out, true)
	if !ok || len(next) != len(app) {
		return nil, errUnsafe
	}
	return next, nil
}

// The factory filesystem can have live sectors beyond the end of the app.
// Reserve only the final two MiB. Neither an app upgrade nor a table change
// may erase the gap or claim nonblank storage.
func cacheSpaceFree(b []byte) bool { return len(b) == flashSize && erased(b[cacheAt:]) }

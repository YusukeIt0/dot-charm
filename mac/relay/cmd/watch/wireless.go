// The optional wireless bundle migrates the old application area once.
// Never patch the common OTA binary with personal bytes.
package main

import (
	"bytes"
	"crypto/elliptic"
	"crypto/sha256"
	"encoding/binary"
	"hash/crc32"
	"os"
	"path/filepath"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/watchpair"
)

const (
	rollbackLoader = "2a71d69b471e20c2bac7fb469f3c6a807b3ebee780e348e5889db0da849ca363"
	wirelessDigest = "434ddb245ea9e513539e7733fffd545cf35cf9e34e6c5739ff6f8014a17bdb4e"
	selectorAt     = 0x9d6000
	selectorSize   = 8192
	radioSize      = 0x170000
	profileAt      = appAt + 2*radioSize
	profileSize    = 0x100000
	pairAt         = 128
)

type wirelessBundle struct{ app, table, key []byte }

func (f *firmware) loadWireless(dir string) error {
	dir = filepath.Join(dir, "Wireless")
	if _, err := os.Stat(dir); os.IsNotExist(err) {
		return nil
	}
	var w wirelessBundle
	for file, field := range map[string]*[]byte{"firmware.bin": &w.app, "partitions.bin": &w.table, "public.bin": &w.key} {
		value, err := os.ReadFile(filepath.Join(dir, file))
		if err != nil {
			return errUnsafe
		}
		*field = value
	}
	x, _ := elliptic.Unmarshal(elliptic.P256(), w.key)
	body, ok := image(w.app, false)
	if x == nil || digest(f.loader) != rollbackLoader || digest(w.table) != wirelessDigest || !ok || len(body) != len(w.app) || !radioImage(body, f.font) {
		return errUnsafe
	}
	f.wireless = &w
	return nil
}

// The first boot has a known valid slot to fall back to, including on the first OTA.
// ESP-IDF uses a little-endian sequence, state, and CRC of the sequence alone.
func initialSelector() []byte {
	data := bytes.Repeat([]byte{255}, selectorSize)
	binary.LittleEndian.PutUint32(data, 1)
	binary.LittleEndian.PutUint32(data[24:], 2) // ESP_OTA_IMG_VALID
	binary.LittleEndian.PutUint32(data[28:], crc32.Update(^uint32(0), crc32.IEEETable, data[:4]))
	return data
}

func makeProfile(language uint32, pet, key, pair []byte) []byte {
	data := make([]byte, 4096+len(pet))
	copy(data, "DCPROF01")
	binary.LittleEndian.PutUint32(data[8:], language)
	binary.LittleEndian.PutUint32(data[12:], uint32(len(pet)))
	copy(data[16:], key)
	h := sha256.Sum256(pet)
	copy(data[96:], h[:])
	copy(data[pairAt:], pair)
	h = sha256.Sum256(data[:4064])
	copy(data[4064:], h[:])
	copy(data[4096:], pet)
	return data
}

func activeSlot(data []byte) (int, bool) {
	var latest uint32
	for _, offset := range []int{selectorAt, selectorAt + 4096} {
		s := data[offset : offset+32]
		if erased(s) {
			continue
		}
		seq := binary.LittleEndian.Uint32(s)
		if seq == 0 || seq == ^uint32(0) || binary.LittleEndian.Uint32(s[28:]) != crc32.Update(^uint32(0), crc32.IEEETable, s[:4]) {
			return 0, false
		}
		switch binary.LittleEndian.Uint32(s[24:]) {
		case 2:
			if seq == latest {
				return 0, false
			}
			if seq > latest {
				latest = seq
			}
		case 3, 4: // invalid or aborted
		default: // Pending verification or unknown. Never assume success.
			return 0, false
		}
	}
	if latest == 0 {
		return 0, false
	}
	return appAt + int((latest-1)%2)*radioSize, true
}

func radioImage(body, font []byte) bool {
	stamp := []byte("DotCharm/S3OTA1:")
	at := bytes.Index(body, stamp) + len(stamp)
	return len(body) <= radioSize && bytes.Contains(body, font[:16]) && bytes.Contains(body, []byte("DCC152A1")) &&
		bytes.Count(body, stamp) == 1 && at+4 <= len(body) && binary.LittleEndian.Uint32(body[at:]) != 0 &&
		!bytes.Contains(body, []byte(pairMarker)) && !bytes.Contains(body, []byte(marker)) && !bytes.Contains(body, []byte(localeMarker))
}

func (w wirelessBundle) existing(data, pair, font []byte) (plan, error) {
	p := data[profileAt : profileAt+profileSize]
	n := int(binary.LittleEndian.Uint32(p[12:]))
	lang := binary.LittleEndian.Uint32(p[8:])
	if (n != 0 && n != atlasSize) || lang >= uint32(len(languages)) ||
		!bytes.Equal(p[:4096+n], makeProfile(lang, p[4096:4096+n], w.key, pair)) {
		return plan{}, errUnsafe
	}
	addr, valid := activeSlot(data)
	if !valid || !bytes.HasPrefix(data[fontAt:], font) {
		return plan{}, errUnsafe
	}
	body, ok := image(data[addr:addr+radioSize], false)
	if !ok || !radioImage(body, font) {
		return plan{}, errUnsafe
	}
	// Do not downgrade a working installation to the bundled release.
	return plan{action: "current"}, nil
}

func (f firmware) wirelessPlan(data []byte, language string, pair []byte) (plan, error) {
	w := f.wireless
	if w == nil || len(data) != flashSize || len(pair) != watchpair.Size || blankSlot(pair) {
		return plan{}, errUnsafe
	}
	table := digest(data[tableAt : tableAt+3072])
	// Do not replace a factory bootloader or assume it supports automatic rollback.
	if !bytes.HasPrefix(data, f.loader) && !erased(data) {
		return plan{}, errUnsafe
	}
	if table == wirelessDigest {
		return w.existing(data, pair, f.font)
	}
	if !erased(data[selectorAt : selectorAt+selectorSize]) {
		return plan{}, errUnsafe
	}

	old, err := f.decide(data, language)
	if err != nil {
		return plan{}, err
	}
	lang := languageIndex(language)
	var pet []byte
	if table == oldTable || table == tableDigest {
		app, ok := image(data[appAt:appAt+appSize], false)
		if !ok {
			return plan{}, errUnsafe
		}
		previous, e := pairSlot(app)
		if e != nil || (!blankSlot(previous) && !bytes.Equal(previous, pair)) {
			return plan{}, errUnsafe
		}
		_, lang, err = languageSlot(app)
		pet, ok = artwork(app)
		if err != nil || !ok {
			return plan{}, errUnsafe
		}
		old.action = "update"
	} else if !erased(data[appAt : appAt+appSize]) {
		return plan{}, errUnsafe
	}

	// Replace only the old application allocation. Clear old image tails that
	// could contain credentials. Keep both Pet cache slots byte-for-byte.
	payload := bytes.Repeat([]byte{255}, appSize)
	copy(payload, w.app)
	copy(payload[profileAt-appAt:], makeProfile(lang, pet, w.key, pair))
	out := plan{action: old.action, pet: len(pet) > 0, writes: []block{{appAt, payload}}}
	for _, b := range old.writes {
		if b.offset == fontAt || b.offset == 0 {
			out.writes = append(out.writes, b)
		}
	}
	out.writes = append(out.writes, block{selectorAt, initialSelector()}, block{tableAt, w.table})
	return out, nil
}

// Decide only the installer family here. The single-slot installer still
// validates its pinned factory/app digests and the snapshot before writing.
// Never use this fallback after migration or for a failed wireless check.
func (f firmware) singleSlot(table string, loader []byte) bool {
	switch table {
	case factoryTable:
		return true
	case oldTable, tableDigest:
		return !bytes.HasPrefix(loader, f.loader)
	}
	return false
}

func (f firmware) prepareWireless(d transport, r request, id string) (plan, []byte, error) {
	data, e := d.read(0, flashSize)
	if e != nil {
		return plan{}, nil, e
	}
	slot, e := watchpair.ForUSB(f.network, id, false)
	if e != nil || len(data) != flashSize {
		return plan{}, nil, errUnsafe
	}
	if slot == nil {
		if r.Action != "inspect" {
			return plan{}, nil, errUnsafe
		}
		// Report only the physical layout. No enrollment, selection for
		// writing or credentials are inferred from an offline inspection.
		if digest(data[tableAt:tableAt+3072]) == wirelessDigest {
			if !bytes.HasPrefix(data, f.loader) {
				return plan{}, nil, errUnsafe
			}
			start := profileAt + pairAt
			if _, err := f.wireless.existing(data, data[start:start+watchpair.Size], f.font); err != nil {
				return plan{}, nil, err
			}
		} else if _, err := f.decide(data, r.Language); err != nil {
			return plan{}, nil, err
		}
		return plan{action: "needsNetwork"}, nil, nil
	}
	if len(slot) > 0 && len(slot) != watchpair.Size {
		return plan{}, nil, errUnsafe
	}
	// During inspection no key has to be generated for a new installation.
	if len(slot) == 0 {
		if digest(data[tableAt:tableAt+3072]) == wirelessDigest {
			return plan{}, nil, errUnsafe
		}
		slot = make([]byte, watchpair.Size)
		slot[0] = 1
	}
	p, e := f.wirelessPlan(data, r.Language, slot)
	if e != nil {
		return plan{}, nil, e
	}
	if r.Action == "inspect" || p.action == "current" {
		return p, nil, nil
	}
	if r.Action != p.action {
		return plan{}, nil, errUnsafe
	}
	if e = d.verifySnapshot(); e != nil {
		return plan{}, nil, e
	}
	slot, e = watchpair.ForUSB(f.network, id, true)
	if e != nil || len(slot) != watchpair.Size {
		return plan{}, nil, errUnsafe
	}
	p, e = f.wirelessPlan(data, r.Language, slot)
	return p, data, e
}

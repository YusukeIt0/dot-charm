package main

import (
	"bytes"
	"encoding/binary"
	"hash/crc32"
	"os"
	"path/filepath"
	"testing"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/watchpair"
)

func TestSelector(t *testing.T) {
	s := initialSelector()
	if len(s) != 8192 || binary.LittleEndian.Uint32(s) != 1 || binary.LittleEndian.Uint32(s[24:]) != 2 ||
		binary.LittleEndian.Uint32(s[28:]) != 0x4743989a || !erased(s[32:]) {
		t.Fatal("invalid initial OTA record")
	}
	if allowed(settingsAt, 8192) || allowed(selectorAt, 12288) || allowed(selectorAt-4096, 8192) {
		t.Fatal("settings boundary")
	}
}

func TestWirelessMigration(t *testing.T) {
	path := os.Getenv("CHARM_WATCH_PAYLOAD")
	if path == "" {
		t.Skip("requires a built C152 installer")
	}
	f, e := loadFirmware(path)
	if e != nil {
		t.Fatal(e)
	}
	if f.wireless == nil {
		t.Skip("wireless package omitted")
	}
	f.network = t.TempDir()
	if os.Chmod(f.network, 0700) != nil || watchpair.Write(f.network, "watch-host", []byte("device.example.ts.net")) != nil {
		t.Fatal("network")
	}
	slot, e := watchpair.ForUSB(f.network, "watch", true)
	if e != nil {
		t.Fatal(e)
	}
	old := f
	old.wireless = nil
	pet := bytes.Repeat([]byte{0x45}, atlasSize)
	prev, e := old.personalize(pet, 5)
	if e != nil {
		t.Fatal(e)
	}
	prev, e = pairedImage(prev, slot)
	if e != nil {
		t.Fatal(e)
	}
	b := emptyFlash()
	copy(b, f.loader)
	copy(b[tableAt:], f.table)
	copy(b[appAt:], prev)
	copy(b[fontAt:], f.font)
	copy(b[settingsAt:], []byte("preferences and Wi-Fi"))
	copy(b[historyAt:], []byte("history"))
	copy(b[imageAt:], []byte("saved image or unknown data"))
	copy(b[emojiAt:], []byte("private emoji cache or unknown data"))
	copy(b[cacheAt:], []byte("newer Pet"))
	copy(b[cacheAt+profileSize:], []byte("previous Pet"))
	original := bytes.Clone(b)
	// No factory dump in the repository. Use the pinned factory identifier
	// for routing, then exercise USB on a personalized single-slot image.
	if !f.singleSlot(factoryTable, []byte("factory")) || !f.singleSlot(oldTable, []byte("factory")) ||
		f.singleSlot(wirelessDigest, []byte("factory")) || f.singleSlot(tableDigest, f.loader) ||
		f.singleSlot("unknown", []byte("factory")) {
		t.Fatal("installer routing")
	}
	legacy := &memoryWatch{flash: bytes.Clone(original)}
	legacy.flash[90] ^= 1
	if _, ok := image(legacy.flash[:tableAt], true); !ok {
		t.Fatal("loader fixture")
	}
	legacyApp, ok := image(legacy.flash[appAt:], false)
	if !ok {
		t.Fatal("app fixture")
	}
	legacyApp[90] ^= 1
	if _, ok := image(legacyApp, true); !ok {
		t.Fatal("app fixture")
	}
	before := bytes.Clone(legacy.flash)
	historyUSB := history{base: filepath.Join(t.TempDir(), "usb")}
	for _, step := range [][2]string{{"inspect", "update"}, {"update", "installed"}, {"inspect", "current"}} {
		got, err := transact(legacy, f, request{Action: step[0], Selection: "watch", Language: "de"}, "watch", historyUSB)
		if err != nil || got.State != step[1] {
			t.Fatal("USB fallback", step, got.State, err)
		}
	}
	if !bytes.Equal(before[:appAt], legacy.flash[:appAt]) || !bytes.Equal(before[appAt+appSize:], legacy.flash[appAt+appSize:]) ||
		!bytes.HasPrefix(legacy.flash[appAt:], prev) {
		t.Fatal("fallback changed owner or layout")
	}
	p, e := f.wirelessPlan(b, "ko", slot)
	if e != nil || len(p.writes) != 3 || !p.pet || p.writes[2].offset != tableAt {
		t.Fatal("upgrade plan", e)
	}
	for _, pos := range []int{0, tableAt, appAt + 123, selectorAt} {
		b[pos] ^= 1
		if _, e = f.wirelessPlan(b, "ko", slot); e == nil {
			t.Fatal("accepted changed or occupied input", pos)
		}
		b[pos] ^= 1
	}
	other := bytes.Clone(slot)
	other[0] ^= 1
	if _, e = f.wirelessPlan(b, "ko", other); e == nil {
		t.Fatal("different Mac")
	}
	h := history{base: filepath.Join(t.TempDir(), "test")}
	for _, source := range [][]byte{original, emptyFlash()} {
		dev := &memoryWatch{flash: bytes.Clone(source)}
		action := "update"
		if erased(source) {
			action = "blank"
		}
		run := func(action, expected string) {
			t.Helper()
			got, err := transact(dev, f, request{Action: action, Selection: "watch", Language: "de"}, "watch", h)
			if err != nil || got.State != expected {
				t.Fatalf("%s: expected %s, got %s (%v)", action, expected, got.State, err)
			}
		}
		offline := f
		offline.network = t.TempDir()
		checkOffline := func() {
			t.Helper()
			writes := len(dev.writes)
			got, e := transact(dev, offline, request{Action: "inspect"}, "watch", h)
			if e != nil || got.State != "needsNetwork" {
				t.Fatal("offline inspection", got.State, e)
			}
			if _, e := transact(dev, offline, request{Action: action, Selection: "watch"}, "watch", h); e == nil || len(dev.writes) != writes {
				t.Fatal("offline write allowed")
			}
		}
		checkOffline()
		run("inspect", action)
		plan, e := f.wirelessPlan(source, "de", slot)
		if e != nil {
			t.Fatal(e)
		}
		for interrupt := 1; interrupt <= len(plan.writes)+1; interrupt++ {
			dev.writes = nil
			dev.failWrite = interrupt
			dev.failBoot = interrupt > len(plan.writes)
			run(action, "recover")
			dev.failWrite, dev.failBoot = 0, false
			run("inspect", "recover")
			run("recover", "restored")
			if !bytes.Equal(dev.flash, source) {
				t.Fatal("interrupted USB recovery changed flash", interrupt)
			}
		}
		run(action, "installed")
		checkOffline()
		run("inspect", "current")
		if !bytes.HasPrefix(dev.flash[appAt:], f.wireless.app) || !erased(dev.flash[appAt+radioSize:profileAt]) ||
			!bytes.Equal(dev.flash[profileAt+pairAt:profileAt+pairAt+len(slot)], slot) {
			t.Fatal("private or missing payload")
		}
		if action == "update" {
			if !bytes.Equal(dev.flash[profileAt+4096:profileAt+4096+len(pet)], pet) ||
				binary.LittleEndian.Uint32(dev.flash[profileAt+8:]) != 5 {
				t.Fatal("lost language or artwork")
			}
			for _, span := range [][2]int{{0, tableAt}, {fontAt, selectorAt}, {selectorAt + selectorSize, appAt}, {appAt + appSize, flashSize}} {
				if !bytes.Equal(dev.flash[span[0]:span[1]], original[span[0]:span[1]]) {
					t.Fatal("unrelated bytes changed")
				}
			}
		}
		sector := dev.flash[selectorAt+4096 : selectorAt+8192]
		binary.LittleEndian.PutUint32(sector, 2)
		binary.LittleEndian.PutUint32(sector[28:], crc32.Update(^uint32(0), crc32.IEEETable, sector[:4]))
		for _, state := range []uint32{0, 1, 2} {
			binary.LittleEndian.PutUint32(sector[24:], state)
			if _, e := f.wirelessPlan(dev.flash, "fr", slot); e == nil {
				t.Fatal("accepted pending or damaged active image")
			}
		}
		copy(dev.flash[appAt+radioSize:], f.wireless.app)
		run("inspect", "current")
		sector[28] ^= 1
		if _, e := f.wirelessPlan(dev.flash, "fr", slot); e == nil {
			t.Fatal("corrupt selector")
		}
		sector[28] ^= 1
		binary.LittleEndian.PutUint32(sector[24:], 4)
		run("inspect", "current")
		dev.flash[fontAt+100] ^= 1
		if _, e := f.wirelessPlan(dev.flash, "fr", slot); e == nil {
			t.Fatal("corrupt font")
		}
		dev.flash[fontAt+100] ^= 1
		dev.flash[profileAt+2048] ^= 1
		if _, e := f.wirelessPlan(dev.flash, "fr", slot); e == nil {
			t.Fatal("damaged profile")
		}
	}
}

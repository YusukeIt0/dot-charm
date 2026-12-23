package main

import (
	"bytes"
	"encoding/binary"
	"os"
	"path/filepath"
	"testing"
)

// The fake models sector erasure, including an interrupted write.
type memoryWatch struct {
	flash                []byte
	writes               []int
	failWrite            int
	failVerify, failBoot bool
}

func (m *memoryWatch) inspect(f firmware) (string, error) {
	p, e := f.decide(m.flash, "")
	return p.action, e
}
func (m *memoryWatch) read(offset, size int) ([]byte, error) {
	return bytes.Clone(m.flash[offset : offset+size]), nil
}
func (m *memoryWatch) verifySnapshot() error {
	if m.failVerify {
		return errIO
	}
	return nil
}
func (m *memoryWatch) write(part block) error {
	m.writes = append(m.writes, part.offset)
	dst := m.flash[part.offset : part.offset+rounded(len(part.data))]
	for i := range dst {
		dst[i] = 255
	}
	if len(m.writes) == m.failWrite {
		copy(dst, part.data[:len(part.data)/2])
		return errIO
	}
	copy(dst, part.data)
	return nil
}
func (m *memoryWatch) reboot() error    { return nil }
func (m *memoryWatch) booted(bool) bool { return !m.failBoot }
func emptyFlash() []byte                { return bytes.Repeat([]byte{255}, flashSize) }
func fixture(t *testing.T) firmware {
	t.Helper()
	app := make([]byte, atlasSize+4096)
	app[0], app[1], app[12], app[23] = 0xe9, 1, 9, 1
	binary.LittleEndian.PutUint32(app[28:], uint32(len(app)-128))
	copy(app[90:], "charm: ready board=30 charm: history=ready")
	copy(app[508-len(localeMarker):], localeMarker)
	binary.LittleEndian.PutUint32(app[508:], 1)
	copy(app[512:], marker)
	app, ok := image(app, true)
	if !ok {
		t.Fatal("bad fixture")
	}
	return firmware{loader: []byte("loader"), table: []byte("table"), font: []byte("font"), app: app}
}
func TestProbeRequirements(t *testing.T) {
	flags := []byte("ESP32-S3 Embedded PSRAM 8MB\nSecure Boot: Disabled\nFlash Encryption: Disabled")
	chip := []byte("Detected flash size: 16MB")
	if !supported(flags, chip) || supported(flags, []byte("Detected flash size: 8MB")) {
		t.Fatal("capacity")
	}
	for _, key := range []string{"ESP32-S3", "Embedded PSRAM 8MB", "Secure Boot: Disabled", "Flash Encryption: Disabled"} {
		if supported(bytes.ReplaceAll(flags, []byte(key), []byte("unknown")), chip) {
			t.Fatal(key)
		}
	}
	for _, name := range []string{"demo.pending", "demo.previous", ".work-abc", ".backup-1.keep"} {
		if scratchName.MatchString(name) {
			t.Fatal("unexpected cleanup target")
		}
	}
}

func requireLanguage(t *testing.T, partition []byte, want uint32) {
	t.Helper()
	app, valid := image(partition, false)
	at, got, err := languageSlot(app)
	if !valid || err != nil || at < 0 || got != want {
		t.Fatalf("invalid image or language, got %d, want %d", got, want)
	}
}

func TestFirstLanguage(t *testing.T) {
	f := fixture(t)
	for tag, want := range map[string]uint32{
		"ja": 0, "en": 1, "ko": 2, "zh-Hant": 3, "zh-Hans": 4, "fr": 5,
		"de": 6, "it": 7, "es": 8, "": 1, "pt-BR": 1, "invalid": 1,
	} {
		t.Run(tag, func(t *testing.T) {
			for _, blank := range []bool{false, true} {
				p, err := f.firstInstall(blank, tag)
				if err != nil || p.writes[0].offset != appAt || p.writes[len(p.writes)-1].offset != tableAt {
					t.Fatal("unexpected install plan", err)
				}
				app := p.writes[0].data
				requireLanguage(t, app, want)
				next, pet, err := f.upgrade(app)
				if err != nil || pet || !bytes.Equal(app, next) {
					t.Fatal("reinstall changed the initial language")
				}
			}
		})
	}
	requireLanguage(t, f.app, 1)
}

func TestLegacyLanguageAndInvalidSlots(t *testing.T) {
	f := fixture(t)
	old := bytes.Clone(f.app)
	clear(old[508-len(localeMarker) : 512])
	old, _ = image(old, true)
	next, _, err := f.upgrade(old)
	if err != nil {
		t.Fatal(err)
	}
	requireLanguage(t, next, 0)
	for _, offset := range []int{508, 512 - len(localeMarker), 220} {
		bad := bytes.Clone(f.app)
		if offset == 508 {
			binary.LittleEndian.PutUint32(bad[offset:], 9)
		} else {
			copy(bad[offset:], localeMarker)
		}
		bad, _ = image(bad, true)
		if _, _, err := f.upgrade(bad); err == nil {
			t.Fatal("accepted invalid language slot")
		}
	}
}

func TestTransferSprite(t *testing.T) {
	f := fixture(t)
	reference := bytes.Clone(f.app)
	custom := bytes.Repeat([]byte{82}, atlasSize)
	app, e := f.personalize(custom, 3)
	if e != nil || !bytes.Equal(reference, f.app) {
		t.Fatal("template changed")
	}
	embedded, ok := artwork(app)
	if !ok || !bytes.Equal(embedded, custom) {
		t.Fatal("lost Pet")
	}
	again, pet, e := f.upgrade(app)
	if e != nil || !pet || !bytes.Equal(app, again) {
		t.Fatal("reinstall changed the app")
	}
	app[64] ^= 1
	if _, _, e = f.upgrade(app); e == nil {
		t.Fatal("corrupt image")
	}
	if _, ok = artwork([]byte("charm: ready board= charm: history=" + marker)); ok {
		t.Fatal("short slot")
	}
	if _, ok = image([]byte{0xe9}, false); ok {
		t.Fatal("short image")
	}
}
func TestRefuseUnsafeWrites(t *testing.T) {
	f := fixture(t)
	h := history{base: filepath.Join(t.TempDir(), "watch")}
	dev := &memoryWatch{flash: emptyFlash()}
	for _, args := range []request{{Action: "blank", Selection: "different"}, {Action: "update", Selection: "one"}, {Action: "install", Selection: "one"}} {
		if _, e := transact(dev, f, args, "one", h); e == nil {
			t.Fatal("changed device or wrong operation")
		}
	}
	dev.failVerify = true
	if _, e := transact(dev, f, request{Action: "blank", Selection: "one"}, "one", h); e == nil {
		t.Fatal("unverified backup")
	}
	dev.flash[settingsAt] = 0
	if _, e := f.decide(dev.flash, ""); e == nil {
		t.Fatal("unknown flash treated as blank")
	}
	if len(dev.writes) != 0 || h.pending() {
		t.Fatal("unexpected write")
	}
	for _, b := range []block{{settingsAt, []byte{1}}, {historyAt, []byte{2}}, {fontAt, make([]byte, imageAt-fontAt+1)}} {
		if h.save(dev.flash, plan{writes: []block{b}}) == nil {
			t.Fatal("unprotected settings, history or images")
		}
	}
}
func TestFontBoundary(t *testing.T) {
	if imageAt != 0x842000 || !allowed(fontAt, emojiAt-fontAt) || allowed(fontAt, emojiAt-fontAt+4096) {
		t.Fatal("unexpected image boundary or legacy recovery range")
	}
	h := history{base: filepath.Join(t.TempDir(), "watch")}
	dev := &memoryWatch{flash: emptyFlash()}
	copy(dev.flash[imageAt:], "saved image")
	p := plan{writes: []block{{fontAt, make([]byte, imageAt-fontAt)}}}
	reset := true
	r, err := writeAndVerify(dev, p, dev.flash, h, "watch", &reset)
	if err != nil || r.State != "installed" || !bytes.HasPrefix(dev.flash[imageAt:], []byte("saved image")) {
		t.Fatal("font write damaged image storage", err)
	}
}
func TestRestoreInterruptedInstall(t *testing.T) {
	f := fixture(t)
	for _, after := range []int{1, 2, 3, 4, 5} {
		h := history{base: filepath.Join(t.TempDir(), "watch")}
		dev := &memoryWatch{flash: emptyFlash(), failWrite: after, failBoot: after == 5}
		run := func(action string) string {
			t.Helper()
			r, e := transact(dev, f, request{Action: action, Selection: "one"}, "one", h)
			if e != nil {
				t.Fatal(e)
			}
			return r.State
		}
		if run("inspect") != "blank" || len(dev.writes) > 0 || run("blank") != "recover" || run("inspect") != "recover" {
			t.Fatal("no recovery prompt")
		}
		dev.failWrite = 0
		if run("recover") != "restored" || !erased(dev.flash) || h.pending() {
			t.Fatal("recovery mismatch")
		}
	}
}
func TestRejectDamagedRecovery(t *testing.T) {
	h := history{base: filepath.Join(t.TempDir(), "watch")}
	f := fixture(t)
	flash := emptyFlash()
	p, _ := f.decide(flash, "")
	if err := h.save(flash, p); err != nil {
		t.Fatal(err)
	}
	if err := h.save(flash, p); err == nil {
		t.Fatal("replaced pending recovery")
	}
	path := h.base + ".pending"
	if err := os.Truncate(path, flashSize); err != nil {
		t.Fatal(err)
	}
	dev := &memoryWatch{flash: flash}
	if err := h.restore(dev); err == nil || len(dev.writes) != 0 {
		t.Fatal("used corrupt backup")
	}
}

// Build-time check of the actual bundle. No USB device or personal files.
func TestBundledInstall(t *testing.T) {
	path := os.Getenv("CHARM_WATCH_PAYLOAD")
	if path == "" {
		t.Skip("bundle check runs during mac/build.sh")
	}
	f, e := loadFirmware(path)
	f.wireless = nil // Exercise the single-slot path even with an optional bundle.
	if e != nil {
		t.Fatal(e)
	}
	h := history{base: filepath.Join(t.TempDir(), "watch")}
	dev := &memoryWatch{flash: emptyFlash()}
	apply := func(action string) {
		t.Helper()
		got, e := transact(dev, f, request{Action: action, Selection: "watch", Language: "fr"}, "watch", h)
		if e != nil || got.State != "installed" || h.pending() {
			t.Fatal(action, got.State, e)
		}
	}
	apply("blank")
	requireLanguage(t, dev.flash[appAt:], 5)
	if dev.writes[len(dev.writes)-1] != tableAt {
		t.Fatal("table must switch last")
	}
	if p, e := f.decide(dev.flash, "de"); e != nil || p.action != "current" {
		t.Fatal("unexpected reinstall")
	}
	custom := bytes.Repeat([]byte{75}, atlasSize)
	prev, e := f.personalize(custom, 1)
	if e != nil {
		t.Fatal(e)
	}
	prev[90] ^= 1
	prev, _ = image(prev, true)
	copy(dev.flash[appAt:], prev)
	copy(dev.flash[historyAt:], []byte("sample conversation"))
	copy(dev.flash[settingsAt:], []byte("sample settings"))
	before := bytes.Clone(dev.flash)
	dev.writes = nil
	apply("update")
	requireLanguage(t, dev.flash[appAt:], 1)
	if len(dev.writes) != 1 || dev.writes[0] != appAt || !bytes.Equal(dev.flash[:appAt], before[:appAt]) {
		t.Fatal("unrelated ranges changed")
	}
	p, e := f.decide(dev.flash, "es")
	if e != nil || p.action != "current" || !p.pet {
		t.Fatal("repeated update")
	}
	now, ok := image(dev.flash[appAt:], false)
	pet, found := artwork(now)
	if !ok || !found || !bytes.Equal(pet, custom) {
		t.Fatal("lost custom Pet")
	}
}

func TestPerOwnerInstallation(t *testing.T) {
	path := os.Getenv("CHARM_WATCH_PAYLOAD")
	if path == "" {
		t.Skip("requires the bundled public image")
	}
	f, e := loadFirmware(path)
	f.wireless = nil // Exercise the single-slot path even with an optional bundle.
	if e != nil {
		t.Fatal(e)
	}
	var previous []byte
	for _, host := range []string{"a.example.ts.net", "different.user.ts.net"} {
		f.network = t.TempDir()
		if os.Chmod(f.network, 0700) != nil || os.WriteFile(filepath.Join(f.network, "watch-host"), []byte(host), 0600) != nil {
			t.Fatal("host")
		}
		h := history{base: filepath.Join(t.TempDir(), "board")}
		dev := &memoryWatch{flash: emptyFlash()}
		step := func(action, want string) {
			t.Helper()
			got, e := transact(dev, f, request{Action: action, Selection: "test", Language: "it"}, "test", h)
			if e != nil || got.State != want {
				t.Fatal(action, got.State, e)
			}
		}
		step("inspect", "blank")
		step("blank", "installed")
		app, ok := image(dev.flash[appAt:], false)
		slot, e := pairSlot(app)
		if !ok || e != nil || !bytes.HasPrefix(slot, []byte(host+"\x00")) || bytes.Equal(slot, previous) {
			t.Fatal("not a private install")
		}
		previous = bytes.Clone(slot)
		if orig, e := pairSlot(f.app); e != nil || !blankSlot(orig) {
			t.Fatal("installer modified")
		}
		step("inspect", "current")
		copy(dev.flash[historyAt:], []byte("history"))
		copy(dev.flash[settingsAt:], []byte("prefs"))
		copy(dev.flash[appAt+appSize:], []byte("factory data"))
		copy(dev.flash[cacheAt:], []byte("cached pet"))
		app[90] ^= 1
		if _, ok = image(app, true); !ok {
			t.Fatal("image")
		}
		saved := bytes.Clone(dev.flash)
		step("inspect", "update")
		step("update", "installed")
		step("inspect", "current")
		now, _ := pairSlot(dev.flash[appAt : appAt+appSize])
		if !bytes.Equal(now, previous) || !bytes.Equal(saved[:appAt], dev.flash[:appAt]) || !bytes.Equal(saved[appAt+appSize:], dev.flash[appAt+appSize:]) {
			t.Fatal("settings or pairing changed")
		}
	}
}

func TestClaimOnlyBlankCache(t *testing.T) {
	b := emptyFlash()
	b[appAt+appSize] = 4
	b[cacheAt-1] = 3
	if !cacheSpaceFree(b) {
		t.Fatal("mistook factory data outside the cache for an occupied slot")
	}
	for _, pos := range []int{cacheAt, cacheAt + 0xfffff, flashSize - 1} {
		b[pos] = 0
		if cacheSpaceFree(b) {
			t.Fatal("accepted occupied cache")
		}
		b[pos] = 255
	}
}

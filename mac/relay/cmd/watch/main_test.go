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
	p, e := f.decide(m.flash)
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

func TestTransferSprite(t *testing.T) {
	f := fixture(t)
	reference := bytes.Clone(f.app)
	custom := bytes.Repeat([]byte{82}, atlasSize)
	app, e := f.personalize(custom)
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
	if _, e := f.decide(dev.flash); e == nil {
		t.Fatal("unknown flash treated as blank")
	}
	if len(dev.writes) != 0 || h.pending() {
		t.Fatal("unexpected write")
	}
	for _, b := range []block{{settingsAt, []byte{1}}, {historyAt, []byte{2}}, {fontAt, make([]byte, historyAt-fontAt+1)}} {
		if h.save(dev.flash, plan{writes: []block{b}}) == nil {
			t.Fatal("unprotected settings or history")
		}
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
	p, _ := f.decide(flash)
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
	if e != nil {
		t.Fatal(e)
	}
	h := history{base: filepath.Join(t.TempDir(), "watch")}
	dev := &memoryWatch{flash: emptyFlash()}
	apply := func(action string) {
		t.Helper()
		got, e := transact(dev, f, request{Action: action, Selection: "watch"}, "watch", h)
		if e != nil || got.State != "installed" || h.pending() {
			t.Fatal(action, got.State, e)
		}
	}
	apply("blank")
	if dev.writes[len(dev.writes)-1] != tableAt {
		t.Fatal("table must switch last")
	}
	if p, e := f.decide(dev.flash); e != nil || p.action != "current" {
		t.Fatal("unexpected reinstall")
	}
	custom := bytes.Repeat([]byte{75}, atlasSize)
	prev, e := f.personalize(custom)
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
	if len(dev.writes) != 1 || dev.writes[0] != appAt || !bytes.Equal(dev.flash[:appAt], before[:appAt]) {
		t.Fatal("unrelated ranges changed")
	}
	p, e := f.decide(dev.flash)
	if e != nil || p.action != "current" || !p.pet {
		t.Fatal("repeated update")
	}
	now, ok := image(dev.flash[appAt:], false)
	pet, found := artwork(now)
	if !ok || !found || !bytes.Equal(pet, custom) {
		t.Fatal("lost custom Pet")
	}
}

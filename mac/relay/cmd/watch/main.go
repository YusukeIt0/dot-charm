// Command charm-watch owns a single USB operation.
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/hostpaths"
	"github.com/YusukeIt0/dot-charm/mac/relay/internal/watchpair"
	"golang.org/x/sys/unix"
)

var (
	errUnsafe   = errors.New("unsupported device or firmware")
	errMismatch = errors.New("payload differs")
	errIO       = errors.New("USB communication failed")
	address     = regexp.MustCompile(`(?i)MAC:\s*([0-9a-f]{2}(?::[0-9a-f]{2}){5})\b`)
	bootLine    = regexp.MustCompile(`charm: ready board=30 (466x466|468x468) touch=1 prefs=1 pet=([01]) `)
)

type request struct{ Port, Action, Selection, Language string }
type result struct{ State, Selection string }

// Detection identifies a connection, never a board. Only inspection returns
// the board selection used by transact to authorize a write or recovery.
type usbPort struct {
	State     string
	Port      string `json:",omitempty"`
	Selection string `json:",omitempty"`
	node      os.FileInfo
	location  string
}

func (p usbPort) matches(other usbPort) bool {
	return p.State == "detected" && other.State == "detected" &&
		p.Port == other.Port && p.Selection == other.Selection && os.SameFile(p.node, other.node)
}

type transport interface {
	inspect(firmware) (string, error)
	read(int, int) ([]byte, error)
	verifySnapshot() error
	write(block) error
	reboot() error
	booted(bool) bool
}
type device struct {
	usb            usbPort
	tool, temp, id string
}

func (d *device) invoke(after string, args ...string) ([]byte, error) {
	if !d.usb.matches(selectPort(d.usb.Port)) {
		return nil, errIO
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	defer cancel()
	argv := []string{"--chip", "esp32s3", "--port", d.usb.Port, "--baud", "921600", "--after", after}
	command := exec.CommandContext(ctx, d.tool, append(argv, args...)...)
	command.Dir = d.temp
	command.Env = []string{"PATH=/usr/bin:/bin", "NO_COLOR=1", "LC_ALL=C", "HOME=" + d.temp, "TMPDIR=" + d.temp}
	out, e := command.CombinedOutput()
	if e != nil && args[0] == "verify-flash" && bytes.Contains(out, []byte("digest mismatch")) {
		return nil, errMismatch
	}
	if e != nil {
		return nil, errIO
	}
	m := address.FindSubmatch(out)
	if m == nil {
		return nil, errIO
	}
	id := digest(bytes.ToLower(m[1]))
	if d.id != "" && d.id != id {
		return nil, errUnsafe
	}
	d.id = id
	return out, nil
}
func supported(flags, chip []byte) bool {
	for _, required := range []string{"ESP32-S3", "Secure Boot: Disabled", "Flash Encryption: Disabled", "Embedded PSRAM 8MB"} {
		if !bytes.Contains(flags, []byte(required)) {
			return false
		}
	}
	return bytes.Contains(chip, []byte("Detected flash size: 16MB"))
}

func (d *device) check() error {
	flags, e := d.invoke("no-reset", "get-security-info")
	if e != nil {
		return e
	}
	chip, e := d.invoke("no-reset", "flash-id")
	if e != nil {
		return e
	}
	if !supported(flags, chip) {
		return errUnsafe
	}
	return nil
}

// A check needs no personal data. Re-evaluate the entire device before writing.
func (d *device) inspect(f firmware) (string, error) {
	table, err := d.read(tableAt, 3072)
	if err != nil {
		return "", err
	}
	switch digest(table) {
	case oldTable:
		app, e := d.read(appAt, appSize)
		if e != nil {
			return "", e
		}
		if _, _, e = f.upgrade(app); e != nil {
			return "", e
		}
		available, e := d.read(cacheAt, flashSize-cacheAt)
		if e != nil {
			return "", e
		}
		if !erased(available) {
			return "", errUnsafe
		}
		return "update", nil
	case tableDigest:
		app, err := d.read(appAt, appSize)
		if err != nil {
			return "", err
		}
		next, _, err := f.upgrade(app)
		if err != nil {
			return "", err
		}
		if !bytes.HasPrefix(app, next) {
			return "update", nil
		}
		font := filepath.Join(d.temp, "font.bin")
		if err = os.WriteFile(font, f.font, 0600); err != nil {
			return "", err
		}
		_, err = d.invoke("no-reset", "verify-flash", "0x10000", font)
		if errors.Is(err, errMismatch) {
			return "update", nil
		}
		return "current", err
	case factoryTable:
		app, err := d.read(fontAt, 809664)
		if err != nil {
			return "", err
		}
		if digest(app) == factoryImage {
			return "install", nil
		}
	default:
		if erased(table) {
			all, err := d.read(0, flashSize)
			if err != nil {
				return "", err
			}
			if erased(all) {
				return "blank", nil
			}
		}
	}
	return "", errUnsafe
}
func (d *device) read(offset, length int) ([]byte, error) {
	path := filepath.Join(d.temp, "snapshot.bin")
	if _, e := d.invoke("no-reset", "read-flash", fmt.Sprint(offset), fmt.Sprint(length), path); e != nil {
		return nil, e
	}
	b, e := os.ReadFile(path)
	if e != nil || len(b) != length {
		return nil, errIO
	}
	return b, nil
}
func (d *device) verifySnapshot() error {
	_, e := d.invoke("no-reset", "verify-flash", "0", filepath.Join(d.temp, "snapshot.bin"))
	return e
}
func (d *device) write(b block) error {
	if !allowed(b.offset, rounded(len(b.data))) {
		return errUnsafe
	}
	name := filepath.Join(d.temp, "payload.bin")
	if e := os.WriteFile(name, b.data, 0600); e != nil {
		return e
	}
	if e := d.check(); e != nil {
		return e
	}
	addr := fmt.Sprintf("0x%x", b.offset)
	if _, e := d.invoke("no-reset", "write-flash", addr, name); e != nil {
		return e
	}
	_, e := d.invoke("no-reset", "verify-flash", addr, name)
	return e
}
func (d *device) reboot() error {
	_, e := d.invoke("hard-reset", "flash-id")
	return e
}
func (d *device) booted(pet bool) bool {
	deadline := time.Now().Add(28 * time.Second)
	for time.Now().Before(deadline) {
		time.Sleep(250 * time.Millisecond)
		fd, e := d.usb.openStatus()
		if e != nil {
			continue
		}
		defer unix.Close(fd)
		if configureStatus(fd) != nil {
			return false
		}
		var buf [1024]byte
		var status []byte
		for time.Now().Before(deadline) {
			n, _ := unix.Read(fd, buf[:])
			if n > 0 {
				status = append(status, buf[:n]...)
				if len(status) > 8192 {
					status = status[len(status)-4096:]
				}
				m := bootLine.FindSubmatch(status)
				if m != nil && (string(m[2]) == "1") == pet && bytes.Contains(status, []byte("charm: history=ready")) {
					return true
				}
			}
			time.Sleep(100 * time.Millisecond)
		}
	}
	return false
}

func perform(r request, base string, paths hostpaths.Paths) (result, error) {
	usb := selectPort(r.Port)
	if usb.State != "detected" {
		return result{State: usb.State}, nil
	}
	f, e := loadFirmware(filepath.Join(base, "Resources", "Watch"))
	if e != nil {
		return result{}, errUnsafe
	}
	dir := paths.Recovery
	if e := os.MkdirAll(dir, 0700); e != nil {
		return result{}, e
	}
	infoDir, e := os.Lstat(dir)
	if e != nil || !infoDir.IsDir() || infoDir.Mode().Perm()&0077 != 0 {
		return result{}, errUnsafe
	}
	lock, e := os.Open(dir)
	if e != nil {
		return result{}, e
	}
	defer lock.Close()
	if unix.Flock(int(lock.Fd()), unix.LOCK_EX|unix.LOCK_NB) != nil {
		return result{}, errIO
	}
	// An interrupted helper may leave a private scratch file. Never remove
	// pending recovery or another helper's files while it owns the lock.
	entries, e := os.ReadDir(dir)
	if e != nil {
		return result{}, e
	}
	for _, item := range entries {
		if scratchName.MatchString(item.Name()) {
			if e := os.RemoveAll(filepath.Join(dir, item.Name())); e != nil {
				return result{}, e
			}
		}
	}
	temp, e := os.MkdirTemp(dir, ".work-")
	if e != nil {
		return result{}, e
	}
	defer os.RemoveAll(temp)
	d := &device{usb: usb, tool: filepath.Join(base, "Helpers", "esptool"), temp: temp}
	if e = d.check(); e != nil {
		if d.id != "" {
			_ = d.reboot()
		}
		return result{}, e
	}
	f.network = paths.Network
	return transact(d, f, r, d.id, history{base: filepath.Join(dir, d.id)})
}

func transact(d transport, f firmware, r request, id string, h history) (out result, err error) {
	reset := true
	defer func() {
		if reset {
			if e := d.reboot(); e != nil && err == nil && out.State != "recover" {
				err = errIO
			}
		}
	}()
	if r.Action != "inspect" && r.Selection != id {
		return result{}, errUnsafe
	}
	if h.pending() {
		if r.Action == "inspect" {
			return result{"recover", id}, nil
		}
		if r.Action != "recover" {
			return result{}, errUnsafe
		}
		if e := h.restore(d); e != nil {
			return result{"recover", id}, nil
		}
		return result{"restored", ""}, nil
	}
	if f.wireless != nil {
		header, e := d.read(0, tableAt+3072)
		if e != nil {
			return result{}, e
		}
		if len(header) != tableAt+3072 {
			return result{}, errUnsafe
		}
		if f.singleSlot(digest(header[tableAt:]), header[:tableAt]) {
			f.wireless = nil
		}
	}
	if f.wireless != nil {
		p, data, e := f.prepareWireless(d, r, id)
		if e != nil {
			return result{}, e
		}
		if data == nil {
			return result{p.action, id}, nil
		}
		return writeAndVerify(d, p, data, h, id, &reset)
	}
	if r.Action == "inspect" {
		action, err := d.inspect(f)
		if err == nil && action == "current" && f.network != "" {
			slot, e := watchpair.ForUSB(f.network, id, false)
			if e != nil {
				return result{}, errUnsafe
			}
			if slot != nil {
				app, e := d.read(appAt, appSize)
				if e != nil {
					return result{}, e
				}
				current, e := pairSlot(app)
				if e != nil {
					return result{}, e
				}
				if blankSlot(current) {
					action = "update"
				} else if !bytes.Equal(current, slot) {
					return result{}, errUnsafe
				}
			}
		}
		return result{action, id}, err
	}
	data, e := d.read(0, flashSize)
	if e != nil {
		return result{}, e
	}
	p, e := f.decide(data, r.Language)
	if e != nil {
		return result{}, e
	}
	if f.network != "" && (r.Action == p.action || (r.Action == "update" && p.action == "current")) {
		enrollment, e := watchpair.ForUSB(f.network, id, false)
		if e != nil {
			return result{}, errUnsafe
		}
		if enrollment != nil {
			if p.action == "current" {
				p.action = "update"
				current, ok := image(data[appAt:appAt+appSize], false)
				if !ok {
					return result{}, errUnsafe
				}
				p.writes = []block{{appAt, current}}
			}
			if len(p.writes) > 0 && p.writes[0].offset == appAt {
				current, e := pairSlot(p.writes[0].data)
				if e != nil || (!blankSlot(current) && !bytes.Equal(enrollment, current)) {
					return result{}, errUnsafe
				}
				if !blankSlot(current) && bytes.Equal(data[appAt:appAt+len(p.writes[0].data)], p.writes[0].data) && len(p.writes) == 1 {
					return result{"current", id}, nil
				}
			}
		}
	}
	if p.action == "current" {
		return result{p.action, id}, nil
	}
	if r.Action != p.action || len(p.writes) == 0 {
		return result{}, errUnsafe
	}
	if e = d.verifySnapshot(); e != nil {
		return result{}, e
	}
	if f.network != "" && p.writes[0].offset == appAt {
		slot, err := watchpair.ForUSB(f.network, id, true)
		if err != nil {
			return result{}, errUnsafe
		}
		if len(slot) > 0 {
			next, err := pairedImage(p.writes[0].data, slot)
			if err != nil {
				return result{}, err
			}
			p.writes[0].data = next
		}
	}
	return writeAndVerify(d, p, data, h, id, &reset)
}

func writeAndVerify(d transport, p plan, data []byte, h history, id string, reset *bool) (result, error) {
	if e := h.save(data, p); e != nil {
		return result{}, e
	}
	for _, part := range p.writes {
		if e := d.write(part); e != nil {
			return result{"recover", id}, nil
		}
	}
	if e := d.reboot(); e != nil {
		return result{"recover", id}, nil
	}
	*reset = false
	if !d.booted(p.pet) {
		return result{"recover", id}, nil
	}
	if e := h.commit(); e != nil {
		return result{"recover", id}, nil
	}
	return result{"installed", ""}, nil
}

func main() {
	unix.Umask(0077)
	var r request
	answer := result{State: "usbRetry"}
	if json.NewDecoder(io.LimitReader(os.Stdin, 2048)).Decode(&r) != nil {
		_ = json.NewEncoder(os.Stdout).Encode(answer)
		return
	}
	if r.Action == "detect" {
		_ = json.NewEncoder(os.Stdout).Encode(detectUSB())
		return
	}
	exe, ee := os.Executable()
	paths, he := hostpaths.Current()
	if ee == nil && he == nil {
		got, err := perform(r, filepath.Dir(filepath.Dir(exe)), paths)
		if err == nil {
			answer = got
		} else if errors.Is(err, errUnsafe) {
			answer.State = "unsupported"
		}
	}
	_ = json.NewEncoder(os.Stdout).Encode(answer)
}

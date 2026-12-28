package main

import (
	"encoding/hex"
	"encoding/json"
	"os"
	"path/filepath"
	"testing"

	"golang.org/x/sys/unix"
)

func addTTY(t *testing.T, root, name, vendor, product string) string {
	t.Helper()
	usb := filepath.Join(filepath.Dir(root), "devices", name)
	iface := filepath.Join(usb, "interface")
	tty := filepath.Join(iface, "tty", name)
	if err := os.MkdirAll(tty, 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(tty, filepath.Join(root, name)); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(iface, filepath.Join(tty, "device")); err != nil {
		t.Fatal(err)
	}
	for filename, value := range map[string]string{"idVendor": vendor, "idProduct": product, "devnum": "7", "interface/tty/" + name + "/dev": "166:12"} {
		if err := os.WriteFile(filepath.Join(usb, filename), []byte(value+"\n"), 0600); err != nil {
			t.Fatal(err)
		}
	}
	return usb
}

func TestLinuxUSBDetection(t *testing.T) {
	root := filepath.Join(t.TempDir(), "tty")
	if err := os.Mkdir(root, 0700); err != nil {
		t.Fatal(err)
	}
	for _, path := range []string{"/dev/ttyACM", "/dev/ttyACM-1", "/dev/ttyACM0/..", "/dev/cu.usbmodem1", "/dev/ttyUSB0", "ttyACM0"} {
		if selectPort(path).State != "unsupported" {
			t.Fatal("accepted unexpected path", path)
		}
	}
	node := func(path, number string) (os.FileInfo, error) {
		if path != "/dev/ttyACM12" || number != "166:12" {
			t.Fatal("unexpected device")
		}
		return os.Stat(root)
	}
	denied := func(string, string) (os.FileInfo, error) { return nil, os.ErrPermission }
	addTTY(t, root, "ttyUSB0", "303a", "1001")
	addTTY(t, root, "ttyACM0", "303a", "0001")
	addTTY(t, root, "ttyACM1", "0000", "1001")
	if scanUSB(root, node).State != "unplugged" {
		t.Fatal("unrelated USB device detected")
	}
	usb := addTTY(t, root, "ttyACM12", "303a", "1001")
	if got, _ := json.Marshal(scanUSB(root, denied)); string(got) != `{"State":"usbPermission"}` {
		t.Fatal("missing permissions not reported")
	}
	p := scanUSB(root, node)
	token, err := hex.DecodeString(p.Selection)
	if err != nil || len(token) != 32 || !p.matches(scanUSB(root, node)) || !p.matches(p.at("/dev/ttyACM12")) ||
		p.at("/dev/ttyACM0").State != "usbRetry" {
		t.Fatal("did not bind detection to one port")
	}
	if got, _ := json.Marshal(p); string(got) != `{"State":"detected","Port":"/dev/ttyACM12","Selection":"`+p.Selection+`"}` {
		t.Fatal("unexpected public detection fields")
	}
	if err := os.WriteFile(filepath.Join(usb, "devnum"), []byte("8\n"), 0600); err != nil {
		t.Fatal(err)
	}
	again := scanUSB(root, node)
	if again.State != "detected" || again.Selection == p.Selection || p.matches(again) {
		t.Fatal("reused port survived a disconnect")
	}
	addTTY(t, root, "ttyACM13", "303a", "1001")
	if scanUSB(root, denied).State != "multiple" {
		t.Fatal("second matching device ignored")
	}
}

func TestLinuxDeviceNode(t *testing.T) {
	if _, err := checkNode("/dev/null", "1:3"); err != nil {
		t.Fatal("character device validation failed", err)
	}
	if _, err := checkNode("/dev/null", "166:12"); err == nil {
		t.Fatal("wrong device number")
	}
	link := filepath.Join(t.TempDir(), "ttyACM12")
	if err := os.Symlink("/dev/null", link); err != nil {
		t.Fatal(err)
	}
	if _, err := checkNode(link, "1:3"); err == nil {
		t.Fatal("accepted symlink")
	}
}

func TestLinuxStatusTTY(t *testing.T) {
	// Only a new pseudoterminal. Never open any attached USB device.
	fd, err := unix.Open("/dev/ptmx", unix.O_RDWR|unix.O_NOCTTY, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer unix.Close(fd)
	if err := configureStatus(fd); err != nil {
		t.Fatal(err)
	}
	got, err := unix.IoctlGetTermios(fd, unix.TCGETS)
	if err != nil || got.Cflag&unix.CBAUD != unix.B115200 || got.Lflag&(unix.ICANON|unix.ECHO) != 0 {
		t.Fatal("expected 115200 without echo or canonical input")
	}
}

package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"syscall"

	"golang.org/x/sys/unix"
)

var portName = regexp.MustCompile(`^/dev/ttyACM[0-9]+$`)

func detectUSB() usbPort { return scanUSB("/sys/class/tty", checkNode) }

func selectPort(path string) usbPort {
	if !portName.MatchString(path) {
		return usbPort{State: "unsupported"}
	}
	return detectUSB().at(path)
}

func (p usbPort) at(path string) usbPort {
	if p.State == "detected" && p.Port != path {
		return usbPort{State: "usbRetry"}
	}
	return p
}

func detectionError(err error) usbPort {
	if errors.Is(err, os.ErrPermission) {
		return usbPort{State: "usbPermission"}
	}
	return usbPort{State: "usbRetry"}
}

func attribute(dir, name string) (string, error) {
	b, err := os.ReadFile(filepath.Join(dir, name))
	return strings.TrimSpace(string(b)), err
}

// Polling must not open the serial port, toggle control lines or run esptool.
// Count matching USB interfaces before checking access to the selected node.
func scanUSB(ttyRoot string, node func(string, string) (os.FileInfo, error)) usbPort {
	entries, err := os.ReadDir(ttyRoot)
	if err != nil {
		return detectionError(err)
	}
	var path, tty, location string
	for _, entry := range entries {
		port := "/dev/" + entry.Name()
		if !portName.MatchString(port) {
			continue
		}
		dir := filepath.Join(ttyRoot, entry.Name())
		iface, err := filepath.EvalSymlinks(filepath.Join(dir, "device"))
		if err != nil {
			return detectionError(err)
		}
		// cdc_acm's parent is the USB interface, one level below the USB device.
		usb := filepath.Dir(iface)
		vendor, err := attribute(usb, "idVendor")
		if err != nil {
			return detectionError(err)
		}
		product, err := attribute(usb, "idProduct")
		if err != nil {
			return detectionError(err)
		}
		if vendor != "303a" || product != "1001" {
			continue
		}
		if path != "" {
			return usbPort{State: "multiple"}
		}
		path, tty, location = port, dir, usb
	}
	if path == "" {
		return usbPort{State: "unplugged"}
	}
	number, err := attribute(tty, "dev")
	if err != nil {
		return detectionError(err)
	}
	info, err := node(path, number)
	if err != nil {
		return detectionError(err)
	}
	devnum, err := attribute(location, "devnum")
	if err != nil {
		return detectionError(err)
	}
	n, err := strconv.ParseUint(devnum, 10, 8)
	if err != nil || n == 0 {
		return usbPort{State: "usbRetry"}
	}
	// The kernel can reuse a ttyACM number after unplugging a watch.
	instance := fmt.Sprintf("%s/%d/%d", location, n, info.Sys().(*syscall.Stat_t).Ino)
	return usbPort{State: "detected", Port: path, Selection: digest([]byte(instance)), node: info, location: location}
}

func checkNode(path, number string) (os.FileInfo, error) {
	info, err := os.Lstat(path)
	if err != nil {
		return nil, err
	}
	dev := info.Sys().(*syscall.Stat_t).Rdev
	if info.Mode()&os.ModeCharDevice == 0 || number != fmt.Sprintf("%d:%d", unix.Major(dev), unix.Minor(dev)) {
		return nil, errUnsafe
	}
	return info, unix.Access(path, unix.R_OK|unix.W_OK)
}

func (p usbPort) openStatus() (int, error) {
	// The final hard reset can re-enumerate the watch. Accept a new node
	// only on the same physical USB port and at the same tty path.
	current := selectPort(p.Port)
	if current.State != "detected" || current.location != p.location {
		return -1, errIO
	}
	fd, err := unix.Open(p.Port, unix.O_RDONLY|unix.O_NOCTTY|unix.O_NONBLOCK|unix.O_NOFOLLOW|unix.O_CLOEXEC, 0)
	if err != nil {
		return -1, err
	}
	var opened unix.Stat_t
	want := current.node.Sys().(*syscall.Stat_t)
	if unix.Fstat(fd, &opened) != nil || opened.Dev != want.Dev || opened.Ino != want.Ino {
		unix.Close(fd)
		return -1, errIO
	}
	return fd, nil
}

func configureStatus(fd int) error {
	t, err := unix.IoctlGetTermios(fd, unix.TCGETS)
	if err != nil {
		return err
	}
	t.Cflag = unix.B115200 | unix.CS8 | unix.CLOCAL | unix.CREAD
	t.Lflag, t.Iflag, t.Oflag = 0, 0, 0
	t.Cc[unix.VMIN], t.Cc[unix.VTIME] = 0, 0
	return unix.IoctlSetTermios(fd, unix.TCSETS, t)
}

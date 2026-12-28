package main

import (
	"os"
	"regexp"

	"golang.org/x/sys/unix"
)

var portName = regexp.MustCompile(`^/dev/cu\.usbmodem[A-Za-z0-9_.-]+$`)

// The Mac app already selects one device through IOKit.
func detectUSB() usbPort { return usbPort{State: "unsupported"} }

func selectPort(path string) usbPort {
	if !portName.MatchString(path) {
		return usbPort{State: "unsupported"}
	}
	info, err := os.Lstat(path)
	if err != nil || info.Mode()&os.ModeCharDevice == 0 {
		return usbPort{State: "unsupported"}
	}
	return usbPort{State: "detected", Port: path, node: info}
}

func (p usbPort) openStatus() (int, error) {
	return unix.Open(p.Port, unix.O_RDONLY|unix.O_NOCTTY|unix.O_NONBLOCK, 0)
}

func configureStatus(fd int) error {
	t, err := unix.IoctlGetTermios(fd, unix.TIOCGETA)
	if err != nil {
		return err
	}
	t.Ispeed, t.Ospeed = 115200, 115200
	t.Lflag &^= unix.ECHO | unix.ICANON
	return unix.IoctlSetTermios(fd, unix.TIOCSETA, t)
}

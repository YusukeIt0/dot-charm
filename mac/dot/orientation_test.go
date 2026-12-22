package main

import (
	"bytes"
	"encoding/binary"
	"image"
	"image/color"
	"image/jpeg"
	"testing"
)

func jpegHeader(order binary.AppendByteOrder, value uint16) []byte {
	// APP0 before EXIF, then the main TIFF directory with one inline SHORT.
	h := []byte{0xff, 0xd8, 0xff, 0xe0, 0, 2, 0xff, 0xe1, 0, 34, 'E', 'x', 'i', 'f', 0, 0}
	if order == binary.LittleEndian {
		h = append(h, 'I', 'I')
	} else {
		h = append(h, 'M', 'M')
	}
	h = order.AppendUint16(h, 42)
	h = order.AppendUint32(h, 8)
	h = order.AppendUint16(h, 1)
	h = order.AppendUint16(h, 0x112)
	h = order.AppendUint16(h, 3)
	h = order.AppendUint32(h, 1)
	h = order.AppendUint16(h, value)
	return append(h, make([]byte, 6)...)
}

func TestJPEGOrientation(t *testing.T) {
	// Four distinct corners in a landscape JPEG, sampled after RGB565 packing.
	src := image.NewRGBA(image.Rect(0, 0, 640, 320))
	colors := [4]color.RGBA{{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}}
	for y := range 320 {
		for x := range 640 {
			src.SetRGBA(x, y, colors[2*(y/160)+x/320])
		}
	}
	var b bytes.Buffer
	if err := jpeg.Encode(&b, src, nil); err != nil {
		t.Fatal(err)
	}
	for i, want := range []string{"RGBW", "GRWB", "WBGR", "BWRG", "RBGW", "BRWG", "WGBR", "GWRB"} {
		for _, order := range []binary.AppendByteOrder{binary.LittleEndian, binary.BigEndian} {
			data := append(jpegHeader(order, uint16(i+1)), b.Bytes()[2:]...)
			frame := pictureFrame(data, "image/jpeg")
			w, h := 320, 160
			if i+1 >= 5 {
				w, h = h, w
			}
			if len(frame) != 5+2*w*h || int(binary.BigEndian.Uint16(frame[1:])) != w || int(binary.BigEndian.Uint16(frame[3:])) != h {
				t.Fatalf("orientation %d: wrong frame dimensions", i+1)
			}
			var got []byte
			for _, at := range []int{0, w - 1, w * (h - 1), w*h - 1} {
				p := binary.LittleEndian.Uint16(frame[5+2*at:]) & 0x8410
				got = append(got, map[uint16]byte{0x8000: 'R', 0x0400: 'G', 0x0010: 'B', 0x8410: 'W'}[p])
			}
			if string(got) != want {
				t.Fatalf("%s orientation %d: got %q, want %s", order, i+1, got, want)
			}
		}
	}
}

func TestJPEGInvalidOrientation(t *testing.T) {
	h := jpegHeader(binary.LittleEndian, 6)
	for i := range h {
		if jpegOrientation(h[:i]) != 1 {
			t.Fatal("incomplete segment")
		}
	}
	for _, offset := range []int{7, 8, 16, 20, 24, 26, 28, 30, 34} {
		bad := bytes.Clone(h)
		bad[offset] = 0xff
		if jpegOrientation(bad) != 1 {
			t.Fatalf("invalid tag at %d", offset)
		}
	}
	if jpegOrientation(append([]byte{0xff, 0xd8, 0xff, 0xda}, h[2:]...)) != 1 {
		t.Fatal("read through scan")
	}
}

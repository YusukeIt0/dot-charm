package pet

import (
	"bytes"
	"encoding/binary"
	"image"
	"image/color"
	"image/png"
	"testing"
)

func TestBothLayouts(t *testing.T) {
	var previous []byte
	for _, rows := range []int{9, 11} {
		sheet := image.NewNRGBA(image.Rect(0, 0, 8*width, rows*height))
		for i := range 6 {
			sheet.SetNRGBA(i*width, 0, color.NRGBA{R: uint8(8 * (i + 1)), A: 255})
			sheet.SetNRGBA(i*width+width-1, 7*height-1, color.NRGBA{G: uint8(4 * (i + 1)), A: 255})
		}
		sheet.SetNRGBA(2*width, 3*height, color.NRGBA{R: 255, G: 255, B: 255, A: 128})
		var buf bytes.Buffer
		if png.Encode(&buf, sheet) != nil {
			t.Fatal("fixture")
		}
		atlas, err := Pack(buf.Bytes())
		if err != nil || len(atlas) != Size {
			t.Fatal("layout")
		}
		const frame = width * height * 2
		for i := range 6 {
			if binary.LittleEndian.Uint16(atlas[i*frame:]) != uint16(i+1)<<11 ||
				binary.LittleEndian.Uint16(atlas[(i+7)*frame-2:]) != uint16(i+1)<<5 {
				t.Fatal("wrong frame")
			}
		}
		if binary.LittleEndian.Uint16(atlas[12*frame:]) != 0x8410 {
			t.Fatal("alpha")
		}
		if previous != nil && !bytes.Equal(previous, atlas) {
			t.Fatal("formats disagree")
		}
		previous = atlas
		if _, err := Pack(buf.Bytes()[:50]); err == nil {
			t.Fatal("truncated")
		}
	}
}

func TestBadSheets(t *testing.T) {
	for _, data := range [][]byte{nil, []byte("not an image"), make([]byte, MaxBytes+1)} {
		if _, e := Pack(data); e == nil {
			t.Fatal("invalid sheet")
		}
	}
	for _, rows := range []int{1, 9, 10} {
		var buf bytes.Buffer
		if png.Encode(&buf, image.NewNRGBA(image.Rect(0, 0, 8*width, rows*height))) != nil {
			t.Fatal("fixture")
		}
		if _, e := Pack(buf.Bytes()); e == nil {
			t.Fatal("empty or wrong layout")
		}
	}
}

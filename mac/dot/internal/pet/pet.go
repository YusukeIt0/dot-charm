// Package pet converts one ChatGPT Pet sprite sheet into the existing
// StopWatch pixel layout. No source metadata survives the conversion.
package pet

import (
	"bytes"
	"encoding/binary"
	"errors"
	"image"
	"image/color"
	_ "image/png"

	_ "golang.org/x/image/webp"
)

const (
	width    = 192
	height   = 208
	Size     = 13 * width * height * 2
	MaxBytes = 8 << 20
)

var invalid = errors.New("invalid Pet sheet")

// Pack accepts both the nine-row and eleven-row formats. The shared rows
// match tools/prepare.py. Use straight alpha so rounding matches Pillow.
func Pack(data []byte) ([]byte, error) {
	if len(data) > MaxBytes {
		return nil, invalid
	}
	c, format, err := image.DecodeConfig(bytes.NewReader(data))
	if err != nil || (format != "png" && format != "webp") ||
		c.Width != 8*width || (c.Height != 9*height && c.Height != 11*height) {
		return nil, invalid
	}
	sheet, kind, err := image.Decode(bytes.NewReader(data))
	if err != nil || kind != format || sheet.Bounds() != image.Rect(0, 0, c.Width, c.Height) {
		return nil, invalid
	}
	out := make([]byte, 0, Size)
	for frame := 0; frame < 13; frame++ {
		row, col := 0, frame
		if frame >= 6 {
			row, col = 6, frame-6
		}
		if frame == 12 {
			row, col = 3, 2
		}
		for y := row * height; y < (row+1)*height; y++ {
			for x := col * width; x < (col+1)*width; x++ {
				p := color.NRGBAModel.Convert(sheet.At(x, y)).(color.NRGBA)
				a := uint16(p.A)
				r, g, b := uint16(p.R)*a/255, uint16(p.G)*a/255, uint16(p.B)*a/255
				out = binary.LittleEndian.AppendUint16(out, ((r>>3)<<11)|((g>>2)<<5)|(b>>3))
			}
		}
	}
	if bytes.Equal(out, make([]byte, Size)) {
		return nil, invalid
	}
	return out, nil
}

// Standard uses the watch's mint circle and two eyes. The same thirteen
// RGB565 frames also work on watches with a personalized USB fallback.
func Standard() []byte {
	out := make([]byte, Size)
	const frame = width * height * 2
	for y := 0; y < height; y++ {
		for x := 0; x < width; x++ {
			dx, dy := x-width/2, y-width*65/100
			var pixel uint16
			if dx*dx+dy*dy <= 48*48 {
				pixel = 0x7f79
			}
			if dx < 0 {
				dx = -dx
			}
			if (dx-16)*(dx-16)+dy*dy <= 4*4 {
				pixel = 0x0944
			}
			binary.LittleEndian.PutUint16(out[(y*width+x)*2:], pixel)
		}
	}
	for i := frame; i < len(out); i += frame {
		copy(out[i:], out[:frame])
	}
	return out
}

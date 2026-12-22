package main

import (
	"bytes"
	"context"
	"crypto/rand"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"image"
	_ "image/jpeg"
	_ "image/png"
	"io"
	"net"
	"net/url"
	"strings"
	"time"

	"golang.org/x/image/draw"
	_ "golang.org/x/image/webp"
)

type picture struct {
	until  time.Time
	cancel context.CancelFunc
	frame  []byte // nil while downloading
}

// Called under the subscription lock after admission and duplicate checks.
// The relay strips this optional local prefix before delivering the text.
func (b *bridge) attach(raw json.RawMessage) string {
	if len(raw) == 0 || b.fetching >= 2 {
		return ""
	}
	var file struct {
		ID   string `json:"file_id"`
		URL  string `json:"download_url"`
		MIME string `json:"mime_type"`
		Name string `json:"file_name"`
	}
	d := json.NewDecoder(bytes.NewReader(raw))
	d.DisallowUnknownFields()
	if d.Decode(&file) != nil || strings.TrimSpace(file.ID) == "" || len(file.ID) > 512 || !destination(file.URL, true) {
		return ""
	}
	u, err := url.Parse(file.URL)
	if err != nil || !strings.HasSuffix(u.Hostname(), ".oaiusercontent.com") || u.RawQuery == "" {
		return ""
	}
	i := &b.chat.inbox
	if i.pictures == nil {
		i.pictures = make(map[string]*picture)
	}
	if len(i.pictures) >= maxPending {
		var oldest string
		for id, p := range i.pictures {
			if oldest == "" || p.until.Before(i.pictures[oldest].until) {
				oldest = id
			}
		}
		i.pictures[oldest].cancel()
		delete(i.pictures, oldest)
	}
	var id [16]byte
	rand.Read(id[:])
	key := hex.EncodeToString(id[:])
	ctx, cancel := context.WithCancel(context.Background())
	p := &picture{until: b.now().Add(inboxTTL), cancel: cancel}
	i.pictures[key] = p
	b.fetching++
	go func() {
		defer cancel()
		data, err := b.fetchFile(ctx, file.URL)
		var frame []byte
		if err == nil && ctx.Err() == nil {
			frame = pictureFrame(data, file.MIME)
		}
		clear(data)
		b.mu.Lock()
		defer b.mu.Unlock()
		b.fetching--
		if b.chat.inbox.pictures[key] == p {
			if frame == nil {
				delete(b.chat.inbox.pictures, key)
			} else {
				p.frame = frame
			}
		}
	}()
	return "\x00" + key
}

// Decode only after bounding the dimensions. Premultiplied RGB gives a black
// background for transparent pixels. The watch receives no source metadata.
func pictureFrame(data []byte, mime string) []byte {
	c, kind, err := image.DecodeConfig(bytes.NewReader(data))
	if err != nil || (kind != "png" && kind != "jpeg" && kind != "webp") ||
		c.Width < 1 || c.Height < 1 || c.Width > 4096 || c.Height > 4096 || c.Width*c.Height > 8<<20 ||
		(mime != "" && strings.ToLower(mime) != "image/"+kind && mime != "application/octet-stream") {
		return nil
	}
	src, format, err := image.Decode(bytes.NewReader(data))
	if err != nil || format != kind || src.Bounds() != image.Rect(0, 0, c.Width, c.Height) {
		return nil
	}
	const side = 320
	long := max(c.Width, c.Height)
	w, h := max(1, (side*c.Width+long/2)/long), max(1, (side*c.Height+long/2)/long)
	dst := image.NewRGBA(image.Rect(0, 0, w, h))
	draw.BiLinear.Scale(dst, dst.Bounds(), src, src.Bounds(), draw.Src, nil)
	// Apply EXIF while packing the scaled pixels. No full-size rotation buffer.
	var orientation uint16 = 1
	if kind == "jpeg" {
		orientation = jpegOrientation(data)
	}
	transpose := orientation >= 5
	if transpose {
		w, h = h, w
	}
	flipX := orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7
	flipY := orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8
	out := make([]byte, 5, 5+2*w*h)
	out[0] = 2
	binary.BigEndian.PutUint16(out[1:], uint16(w))
	binary.BigEndian.PutUint16(out[3:], uint16(h))
	for y := range h {
		for x := range w {
			u, v := x, y
			if flipX {
				u = w - 1 - u
			}
			if flipY {
				v = h - 1 - v
			}
			if transpose {
				u, v = v, u
			}
			p := dst.Pix[dst.PixOffset(u, v):]
			value := uint16(p[0]>>3)<<11 | uint16(p[1]>>2)<<5 | uint16(p[2]>>3)
			out = binary.LittleEndian.AppendUint16(out, value)
		}
	}
	return out
}

func (b *bridge) servePicture(c net.Conn) {
	var key [32]byte
	if _, err := io.ReadFull(c, key[:]); err != nil {
		return
	}
	reply := []byte{0}
	err := b.update(func(*state) error {
		if p := b.chat.inbox.pictures[string(key[:])]; p != nil {
			reply = p.frame
			if reply == nil {
				reply = []byte{1}
			}
		}
		return nil
	})
	if err == nil {
		c.Write(reply)
	}
}

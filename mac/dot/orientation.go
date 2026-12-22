package main

import (
	"bytes"
	"encoding/binary"
)

// Read only EXIF's primary image orientation. Stop at the first scan so
// neither a thumbnail nor compressed pixels can supply an orientation.
func jpegOrientation(data []byte) uint16 {
	if len(data) < 2 || data[0] != 0xff || data[1] != 0xd8 {
		return 1
	}
	data = data[2:]
	for len(data) >= 4 && data[0] == 0xff {
		marker := data[1]
		if marker == 0xff { // marker padding
			data = data[1:]
			continue
		}
		if marker == 0xda || marker == 0xd9 {
			break
		}
		data = data[2:]
		n := int(binary.BigEndian.Uint16(data))
		if n < 2 || n > len(data) {
			break
		}
		if marker == 0xe1 && bytes.HasPrefix(data[2:n], []byte("Exif\x00\x00")) {
			return tiffOrientation(data[8:n])
		}
		data = data[n:]
	}
	return 1
}

func tiffOrientation(data []byte) uint16 {
	if len(data) < 10 {
		return 1
	}
	var order binary.ByteOrder
	switch string(data[:4]) {
	case "II*\x00":
		order = binary.LittleEndian
	case "MM\x00*":
		order = binary.BigEndian
	default:
		return 1
	}
	offset := order.Uint32(data[4:])
	if offset < 8 || offset > uint32(len(data)-2) {
		return 1
	}
	data = data[offset:]
	count := int(order.Uint16(data))
	data = data[2:]
	if count > len(data)/12 {
		return 1
	}
	for range count {
		// One SHORT fits in the entry itself. Never follow other offsets.
		if order.Uint16(data) == 0x112 && order.Uint16(data[2:]) == 3 && order.Uint32(data[4:]) == 1 {
			if value := order.Uint16(data[8:]); value >= 1 && value <= 8 {
				return value
			}
		}
		data = data[12:]
	}
	return 1
}

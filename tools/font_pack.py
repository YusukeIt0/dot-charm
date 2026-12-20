"""Build one complete, random-access font from a single OpenType face."""
from ctypes import string_at
from hashlib import sha256
from pathlib import Path
from struct import pack
from zlib import compress, decompress

import freetype
import uharfbuzz as hb

EM = 34
GROUP = 32
# Four alpha samples per byte, low bits first.
LEVELS = bytes(x >> 6 for x in range(256))


def bitmap(reader, gid):
    reader.load_glyph(gid, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_NO_HINTING)
    slot = reader.glyph
    b = slot.bitmap
    if b.pitch != b.width:
        raise ValueError("Expected tightly packed FreeType grayscale rows")
    alpha = string_at(b._FT_Bitmap.buffer, b.width * b.rows).translate(LEVELS)
    alpha += bytes(-len(alpha) % 4)
    data = bytes(a | b << 2 | c << 4 | d << 6
                 for a, b, c, d in zip(alpha[::4], alpha[1::4], alpha[2::4], alpha[3::4]))
    return pack("<BBbbB", b.width, b.rows, slot.bitmap_left, slot.bitmap_top,
                (slot.advance.x + 32) // 64) + data


def localized(font, cp, language):
    buf = hb.Buffer()
    buf.add_codepoints([cp])
    buf.guess_segment_properties()
    buf.language = language
    hb.shape(font, buf)
    ids = buf.glyph_infos
    if len(ids) == 1 and ids[0].codepoint:
        return ids[0].codepoint
    return font.get_nominal_glyph(cp)


def maps(font, locales, output):
    # All characters share a base map. Let the font supply localized forms.
    # Identical maps share storage, including locales without overrides.
    base = {cp: font.get_nominal_glyph(cp) for cp in font.face.unicodes}
    variations = {}
    for selector in font.face.variation_selectors:
        tag = selector - (0xfe00 if selector < 0xe0100 else 0xe0100 - 16) + 1
        for cp in font.face.variation_unicodes(selector):
            variations[cp | (tag << 21)] = font.get_variation_glyph(cp, selector)
    saved = {}

    def write(entries):
        blob = b"".join(pack("<IH", key, gid) for key, gid in sorted(entries.items()))
        if blob not in saved:
            saved[blob] = (len(output), len(entries))
            output.extend(blob)
        return "{%d,%d}" % saved[blob]

    rows = [write({**base, **variations})]
    for locale in locales:
        rows.append(write({cp: form for cp, gid in base.items()
                           if (form := localized(font, cp, locale)) != gid}))
    return ",".join(rows)


def build_font(path: Path, locales):
    font = hb.Font(hb.Face(path.read_bytes()))
    reader = freetype.Face(str(path))
    reader.set_pixel_sizes(0, EM)
    count = reader.num_glyphs
    if count != font.face.glyph_count or not 1 <= count <= 65535:
        raise ValueError("Unsupported glyph count")
    # A content ID ties this specific font file to its firmware.
    data = bytearray(16)
    ranges = maps(font, locales, data)
    index = len(data)
    blocks = (count + GROUP - 1) // GROUP
    data.extend(bytes((blocks + 1) * 4))
    offsets = []
    largest = 0
    for start in range(0, count, GROUP):
        raw = b"".join(bitmap(reader, i) for i in range(start, min(count, start + GROUP)))
        largest = max(largest, len(raw))
        block = compress(raw, level=9)
        if decompress(block) != raw:
            raise ValueError("Font block mismatch")
        offsets.append(len(data))
        data.extend(block)
    offsets.append(len(data))
    data[index:index + 4 * len(offsets)] = pack(f"<{len(offsets)}I", *offsets)
    data[:16] = sha256(data[16:]).digest()[:16]
    identity = ",".join(map(str, data[:16]))
    spec = f"""#pragma once
#include <stdint.h>
namespace charm {{
struct FontMap {{ uint32_t offset, count; }};
constexpr FontMap maps[] = {{{ranges}}};
constexpr unsigned em = {EM}, group = {GROUP}, glyphCount = {count}, maxBlock = {largest};
constexpr unsigned fontIndex = {index}, fontBytes = {len(data)};
constexpr uint8_t fontId[] = {{{identity}}};
}}
"""
    print(f"{count} glyphs, {blocks} verified blocks, {len(data)} font bytes")
    return data, spec

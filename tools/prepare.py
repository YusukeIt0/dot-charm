"""Pack fixed UI copy and an optional local sprite sheet for flash."""
from argparse import ArgumentParser
from pathlib import Path
import json
from array import array
import sys

import freetype
from PIL import Image
import uharfbuzz as hb
from zones import write_zones

ROOT = Path(__file__).resolve().parents[1]
CATALOG = json.loads((ROOT / "tools/labels.json").read_text(encoding="utf-8"))
NETWORK = json.loads((ROOT / "tools/network.json").read_text(encoding="utf-8"))
NET_SIZES = (25, 21, 22, 22, 20, 21, 23, 23, 23, 22, 20, 20, 20, 20, 21, 23, 21, 24, 21, 21, 22, 19, 21)
LOCALES = ("ja", "en", "ko", "zh-Hant", "zh-Hans", "fr", "de", "it", "es")
SIZES = (27, 30, 28, 26, 26, 30, 34, 26, 26, 26, 26, 23, 24, 25, 25, 22, 24, 22)
POSES = [(0, index) for index in range(6)] + [(6, index) for index in range(6)] + [(3, 2)]


def render(font, reader, locale, text, pixels):
    font.scale = (pixels * 64, pixels * 64)
    reader.set_pixel_sizes(0, pixels)
    buffer = hb.Buffer()
    buffer.add_str(text)
    buffer.guess_segment_properties()
    buffer.language = locale
    hb.shape(font, buffer)
    cursor = 0
    outlines = []
    for info, position in zip(buffer.glyph_infos, buffer.glyph_positions):
        if not info.codepoint:
            raise ValueError(f"Missing glyph in {locale}: {text}")
        reader.load_glyph(info.codepoint, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_NO_HINTING)
        glyph = reader.glyph
        bitmap = glyph.bitmap
        left = (cursor + position.x_offset + 32) // 64 + glyph.bitmap_left
        top = -glyph.bitmap_top - position.y_offset // 64
        outlines.append((left, top, bitmap.width, bitmap.rows, bitmap.pitch, bytes(bitmap.buffer)))
        cursor += position.x_advance
    xmin = min(part[0] for part in outlines)
    ymin = min(part[1] for part in outlines)
    width = max(left + span for left, _, span, *_ in outlines) - xmin
    height = max(top + rows for _, top, _, rows, *_ in outlines) - ymin
    ink = bytearray((width * height + 1) // 2)
    for left, top, span, rows, pitch, coverage in outlines:
        for row in range(rows):
            for column in range(span):
                index = (top - ymin + row) * width + left - xmin + column
                value = coverage[row * pitch + column] >> 4
                ink[index // 2] |= value << (4 * (index % 2))
    return width, height, ink


def pack_font(path, store):
    font = hb.Font(hb.Face(path.read_bytes()))
    reader = freetype.Face(str(path))
    result = []
    for locale in LOCALES:
        words = CATALOG[locale]
        assert len(words) == len(SIZES)
        labels = []
        assert len(NETWORK[locale]) == len(NET_SIZES)
        strings = words + words[8:10] * 2 + NETWORK[locale]
        for index, (text, pixels) in enumerate(zip(strings, SIZES + (30, 30, 34, 34) + NET_SIZES)):
            width, height, ink = render(font, reader, locale, text, pixels)
            limit = 340 if index not in (0, 2, 3) else 276
            if index >= 22:
                limit = {23: 79, 27: 180, 31: 105, 36: 158, 38: 213, 41: 232}.get(index, 282)
                while width > limit and pixels > 16:
                    pixels -= 1
                    width, height, ink = render(font, reader, locale, text, pixels)
            if index == 17:
                # Fit the clock status inside the top arc of the round panel.
                limit = 232
                if height > 30:
                    raise ValueError(f"Clock status too tall in {locale}")
            if width > limit:
                raise ValueError(f"Label too wide at {pixels}px: {locale}, {text}, {width}")
            labels.append(f"{{{len(store)},{width},{height}}}")
            store.extend(ink)
        result.append("{" + ",".join(labels) + "}")
    return ",\n".join(result)


def pack_companion(path):
    with Image.open(path) as source:
        if source.size != (1536, 2288) or source.format not in ("PNG", "WEBP"):
            raise ValueError("Expected a 1536 x 2288 PNG or WebP sprite sheet")
        rgba = source.convert("RGBA").load()
    frames = array("H")
    for row, column in POSES:
        for vertical in range(row * 208, row * 208 + 208):
            for horizontal in range(column * 192, column * 192 + 192):
                red, green, blue, alpha = rgba[horizontal, vertical]
                frames.append(((red * alpha // 255 >> 3) << 11) |
                              ((green * alpha // 255 >> 2) << 5) |
                              (blue * alpha // 255 >> 3))
    if sys.byteorder != "little":
        frames.byteswap()
    return frames.tobytes()


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--font", required=True, type=Path)
    parser.add_argument("--sprite", type=Path)
    args = parser.parse_args()
    runtime = ROOT / ".runtime"
    runtime.mkdir(exist_ok=True, mode=0o700)
    include = ROOT / "include"
    include.mkdir(exist_ok=True)
    write_zones(include / "charm_zones.h")
    store = bytearray()
    labels = pack_font(args.font, store)
    store.extend(bytes(-len(store) % 4))
    offset = len(store)
    if args.sprite:
        store.extend(pack_companion(args.sprite))
    (runtime / "atlas.bin").write_bytes(store)
    (include / "charm_assets.h").write_text(
        "#pragma once\n#include <stdint.h>\n"
        'extern "C" const uint8_t charm_atlas[];\n'
        "struct Label { uint32_t offset; uint16_t width, height; };\n"
        f"static const Label labels[][{22 + len(NET_SIZES)}] = {{\n" + labels + "\n};\n"
        f"constexpr uint32_t petOffset = {offset};\n"
        f"constexpr bool hasPet = {'true' if args.sprite else 'false'};\n"
    )
    print(f"{len(LOCALES)} locales, {offset} text bytes, {len(store) - offset} sprite bytes")


if __name__ == "__main__":
    main()

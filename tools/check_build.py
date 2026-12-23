"""Validate the dedicated StopWatch layout and its matched binaries offline."""
from hashlib import sha256
from pathlib import Path
from struct import unpack_from

ROOT = Path(__file__).resolve().parents[1]
TABLE = 0x8000
FONT = 0x10000
EMOJI = 0x850000
IMAGES = EMOJI - 7 * 8192
HISTORY = 0x9a0000
APP = 0xa10000
LAYOUT = [
    (1, 0x40, FONT, HISTORY - FONT, b"typeface"),
    (1, 0x41, HISTORY, 192 * 1024, b"history"),
    (1, 2, 0x9d0000, 0x6000, b"nvs"),
    (1, 3, 0x9e0000, 0x10000, b"coredump"),
    (0, 0, APP, 0x3e0000, b"charm"),
    (1, 0x42, 0xe00000, 0x200000, b"pet"),
]


def check_build(root=ROOT, *, installer=False, build_root=None):
    build = (build_root or root / ".pio/build") / ("installer" if installer else "stopwatch")
    table = (build / "partitions.bin").read_bytes()
    font = (root / ".runtime/font.bin").read_bytes()
    app = (build / "firmware.bin").read_bytes()
    sprite = (root / ".runtime/atlas.bin").read_bytes()
    end = len(LAYOUT) * 32
    if len(table) != 3072 or table[end:end+2] != b"\xeb\xeb":
        raise ValueError("Unexpected partition table")
    for i, expected in enumerate(LAYOUT):
        magic, kind, subtype, start, size, name, flags = unpack_from("<HBBII16sI", table, i * 32)
        if magic != 0x50aa or flags or (kind, subtype, start, size, name.rstrip(b"\0")) != expected:
            raise ValueError(f"Unexpected partition {i}")
    if not (0 < len(app) <= LAYOUT[4][3] and app[0] == 0xe9 and 16 < len(font) <= IMAGES - FONT):
        raise ValueError("Invalid application or font size")
    if sha256(font[16:]).digest()[:16] != font[:16] or font[:16] not in app:
        raise ValueError("Font does not match firmware. Clean and rebuild.")
    if installer:
        pairing = b"DotCharm/Pair1:"
        if app.count(pairing) != 1 or pairing + bytes(2816) not in app:
            raise ValueError("Expected a blank installer pairing slot")
        marker = b"DotCharm/Atlas1:"
        if app.count(marker) != 1 or marker + bytes(4 + 13 * 192 * 208 * 2) not in app or (sprite and sprite in app):
            raise ValueError("Expected a blank installer sprite slot")
        locale = b"DotCharm/Locale:"
        if app.count(locale) != 1 or locale + b"\x01\x00\x00\x00" + marker not in app:
            raise ValueError("Expected one installer language slot with an English fallback")
    elif sprite and sprite not in app:
        raise ValueError("Sprite does not match firmware. Clean and rebuild.")
    print(f"Dedicated layout OK: {len(app)} application + {len(font)} font bytes")
    return [(APP, app), (FONT, font), (TABLE, table)]


if __name__ == "__main__":
    check_build()

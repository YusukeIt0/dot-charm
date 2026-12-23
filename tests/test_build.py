"""Exercise the release layout checks with synthetic data, never a flash dump."""
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
from struct import pack_into
from tempfile import TemporaryDirectory
import unittest

from tools.check_build import APP, FONT, HISTORY, IMAGES, LAYOUT, TABLE, check_build
from tools.watch_update import verify


class BuildChecks(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        build = self.root / ".pio/build/stopwatch"
        runtime = self.root / ".runtime"
        build.mkdir(parents=True)
        runtime.mkdir()
        self.table = build / "partitions.bin"
        self.app = build / "firmware.bin"
        self.font = runtime / "font.bin"
        self.sprite = runtime / "atlas.bin"
        data = bytearray(3072)
        for i, entry in enumerate(LAYOUT):
            pack_into("<HBBII16sI", data, i * 32, 0x50aa, *entry, 0)
        end = len(LAYOUT) * 32
        data[end:end+2] = b"\xeb\xeb"
        self.table.write_bytes(data)
        payload = b"test font"
        identity = sha256(payload).digest()[:16]
        self.font.write_bytes(identity + payload)
        self.app.write_bytes(b"\xe9" + identity)
        self.sprite.write_bytes(b"")

    def test_installer_reserves_a_blank_slot_without_packaging_private_art(self):
        target = self.root / "other-build/installer"
        target.mkdir(parents=True)
        (target / "partitions.bin").write_bytes(self.table.read_bytes())
        self.sprite.write_bytes(b"private companion")
        image = target / "firmware.bin"
        locale = b"DotCharm/Locale:\x01\x00\x00\x00"
        body = self.app.read_bytes() + b"DotCharm/Pair1:" + bytes(2816) + locale + b"DotCharm/Atlas1:" + bytes(4 + 13 * 192 * 208 * 2)
        image.write_bytes(body)
        with redirect_stdout(StringIO()):
            check_build(self.root, installer=True, build_root=target.parent)
        for bad in (body[:-1] + b"x", body + self.sprite.read_bytes(), body + b"DotCharm/Atlas1:"):
            image.write_bytes(bad)
            with self.assertRaisesRegex(ValueError, "blank installer"):
                check_build(self.root, installer=True, build_root=target.parent)
        for bad in (body.replace(locale, b""), body + locale, body.replace(locale, locale[:-1] + b"x")):
            image.write_bytes(bad)
            with self.assertRaisesRegex(ValueError, "language slot"):
                check_build(self.root, installer=True, build_root=target.parent)

    def test_settings_are_outside_all_write_ranges(self):
        with redirect_stdout(StringIO()):
            parts = check_build(self.root)
        self.assertEqual([addr for addr, _ in parts], [APP, FONT, TABLE])
        for _, _, offset, size, name in LAYOUT:
            if name == b"nvs":
                self.assertEqual((offset, size), (0x9d0000, 0x6000))
            else:
                self.assertTrue(offset + size <= 0x9d0000 or offset >= 0x9d6000)

    def test_table_cannot_move_preferences(self):
        data = bytearray(self.table.read_bytes())
        pack_into("<I", data, 2 * 32 + 4, 0x9c0000)
        self.table.write_bytes(data)
        with self.assertRaisesRegex(ValueError, "partition"):
            check_build(self.root)

    def test_upgrade_from_single_and_multi_network_layout(self):
        # The old font reservation ended at NVS. Only its unused tail changes.
        self.assertEqual(HISTORY, 0x9a0000)
        self.assertEqual(LAYOUT[:2], [
            (1, 0x40, 0x10000, 0x990000, b"typeface"),
            (1, 0x41, 0x9a0000, 0x30000, b"history"),
        ])
        self.assertEqual(HISTORY + 192 * 1024, 0x9d0000)
        self.assertEqual(LAYOUT[2:], [
            (1, 2, 0x9d0000, 0x6000, b"nvs"),
            (1, 3, 0x9e0000, 0x10000, b"coredump"),
            (0, 0, 0xa10000, 0x3e0000, b"charm"),
            (1, 0x42, 0xe00000, 0x200000, b"pet"),
        ])
        with redirect_stdout(StringIO()):
            for offset, data in check_build(self.root):
                self.assertTrue(offset + len(data) <= HISTORY or offset >= 0x9d6000)

    def test_font_stops_before_image_storage(self):
        self.assertEqual(IMAGES, 0x842000)
        payload = bytes(IMAGES - FONT - 16)
        identity = sha256(payload).digest()[:16]
        self.font.write_bytes(identity + payload)
        self.app.write_bytes(b"\xe9" + identity)
        with redirect_stdout(StringIO()):
            check_build(self.root)
        with self.font.open("ab") as font:
            font.write(b"x")
        with self.assertRaisesRegex(ValueError, "size"):
            check_build(self.root)
        with self.assertRaisesRegex(ValueError, "image storage"):
            verify(self.app.parent, self.font.parent)

    def test_application_must_fit(self):
        with self.app.open("r+b") as app:
            app.truncate(0x3e0000 + 1)
        with self.assertRaisesRegex(ValueError, "size"):
            check_build(self.root)

    def test_corrupt_font_is_rejected(self):
        self.font.write_bytes(self.font.read_bytes() + b"changed")
        with self.assertRaisesRegex(ValueError, "Font"):
            check_build(self.root)

    def test_font_must_belong_to_application(self):
        self.app.write_bytes(b"\xe9other build")
        with self.assertRaisesRegex(ValueError, "Font"):
            check_build(self.root)

    def test_stale_companion_is_rejected(self):
        self.sprite.write_bytes(b"different artwork")
        with self.assertRaisesRegex(ValueError, "Sprite"):
            check_build(self.root)

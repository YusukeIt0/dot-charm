"""Exercise the release layout checks with synthetic data, never a flash dump."""
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
from struct import pack_into
from tempfile import TemporaryDirectory
import unittest

from tools.check_build import APP, FONT, LAYOUT, TABLE, check_build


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
        data[128:130] = b"\xeb\xeb"
        self.table.write_bytes(data)
        payload = b"test font"
        identity = sha256(payload).digest()[:16]
        self.font.write_bytes(identity + payload)
        self.app.write_bytes(b"\xe9" + identity)
        self.sprite.write_bytes(b"")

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
        pack_into("<I", data, 32 + 4, 0x9c0000)
        self.table.write_bytes(data)
        with self.assertRaisesRegex(ValueError, "partition"):
            check_build(self.root)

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

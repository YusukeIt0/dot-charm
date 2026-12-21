"""Use synthetic sheets only. The shared rows must produce identical watch frames."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from prepare import pack_companion
sys.path.pop(0)


class CompanionChecks(unittest.TestCase):
    def test_both_layouts_and_formats(self):
        frame = 192 * 208 * 2
        expected = bytearray(13 * frame)
        expected[0:2] = b"\x00\xf8"
        expected[6 * frame:6 * frame + 2] = b"\xe0\x07"
        expected[-2:] = b"\x10\x84"
        with TemporaryDirectory() as tmp:
            for height, suffix in ((1872, "webp"), (2288, "png")):
                sprite = Image.new("RGBA", (1536, height))
                sprite.putpixel((0, 0), (255, 0, 0, 255))
                sprite.putpixel((0, 6 * 208), (0, 255, 0, 255))
                sprite.putpixel((3 * 192 - 1, 4 * 208 - 1), (255, 255, 255, 128))
                path = Path(tmp) / f"sample.{suffix}"
                sprite.save(path, lossless=True)
                self.assertTrue(pack_companion(path) == expected)

    def test_bad_layout(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.png"
            Image.new("RGBA", (1536, 2080)).save(path)
            with self.assertRaises(ValueError):
                pack_companion(path)

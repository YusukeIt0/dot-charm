"""Exercise the release entry point with synthetic native and watch payloads."""
from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
from tempfile import TemporaryDirectory
import unittest

import bootstrap
from dotcharm.protocol import LANGUAGES

LINUX = Path(__file__).resolve().parents[1]
ARCHIVE = bootstrap.ASSET


class Archive(unittest.TestCase):
    def setUp(self):
        work = TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name) / "build root"
        self.out = self.root / "release files"
        self.app = self.root / "linux"
        self.app.mkdir(parents=True)
        for name in ("build.sh", "archive.py"):
            shutil.copyfile(LINUX / name, self.app / name)
        self.write("linux/run.py")
        self.write("linux/bootstrap.py")
        for subdir in ("", "cli", "core", "desktop", "host", "i18n", "service"):
            self.write(f"linux/dotcharm/{subdir}/__init__.py", "")
        shutil.copyfile(LINUX / "dotcharm/protocol.py", self.app / "dotcharm/protocol.py")
        self.write("linux/dotcharm/host/example.py")
        shutil.copyfile(LINUX / "dotcharm/desktop/updates.py", self.app / "dotcharm/desktop/updates.py")
        self.write("linux/dotcharm/desktop/style.css")
        self.write("assets/readme/icon.svg")
        for code in LANGUAGES:
            self.write(f"linux/dotcharm/i18n/{code}.json")
            self.write(f"mac/Resources/{code}.lproj/Localizable.strings")
        for path in ("linux/dotcharm/host/session.json", "linux/dotcharm/desktop/.local.py",
                     "linux/dotcharm/__pycache__/cache.pyc", "linux/dotcharm/i18n/extra.json",
                     "linux/dotcharm/.runtime/secret.py", "linux/tests/test_example.py"):
            self.write(path, "EXCLUDED")
        self.write("linux/pack-helpers.sh", """
set -eu
mkdir -p "$1/Helpers" "$1/Resources" "$2"
for tool in charm-{network,dot,speech,speech-avx2}; do echo tool > "$1/Helpers/$tool"; done
for file in LICENSE Unicode-LICENSE.txt {Dot,Network,Speech}Notices.txt; do echo notice > "$1/Resources/$file"; done
echo EXCLUDED > "$1/Helpers/unexpected"
echo EXCLUDED > "$2/temporary"
""")
        self.write("linux/pack-watch.sh", """
set -eu
test -f "$2/temporary"
for tool in charm-watch esptool; do echo tool > "$1/Helpers/$tool"; done
echo notice > "$1/Resources/WatchNotices.txt"
mkdir "$1/Resources/Watch"
for file in {bootloader,firmware,partitions,font}.bin {esptool,Noto}-LICENSE; do
  echo watch > "$1/Resources/Watch/$file"
done
echo EXCLUDED > "$1/Resources/Watch/private.bin"
""")

    def write(self, name, contents="fixture"):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents)

    def build(self, version="1.2.3", *, fail=False):
        result = subprocess.run(["bash", self.app / "build.sh", version, self.out], cwd=self.root,
                                capture_output=True, text=True)
        self.assertEqual(result.returncode == 0, not fail, result.stderr)
        self.assertFalse(list(self.out.glob(".dot-charm.*")))

    def test_public_files_modes_checksum_and_reproducibility(self):
        self.build()
        archive = self.out / ARCHIVE
        data = archive.read_bytes()
        self.assertEqual((self.out / (ARCHIVE + ".sha256")).read_text(),
                         f"{sha256(data).hexdigest()}  {ARCHIVE}\n")
        self.assertEqual(archive.stat().st_nlink, 1)
        bootstrap.unpack(archive, self.root / "installed", "1.2.3")
        with tarfile.open(archive) as tar:
            names = tar.getnames()
            self.assertEqual(names, sorted(set(names)))
            self.assertEqual({n.split("/")[0] for n in names},
                             {"run.py", "bootstrap.py", "Helpers", "Resources", "dotcharm"})
            for name in ("dotcharm/host/example.py", "dotcharm/desktop/style.css",
                         "dotcharm/desktop/updates.py", "Resources/dot-charm.svg",
                         "Resources/Watch/font.bin", "Helpers/charm-speech-avx2", "Helpers/esptool"):
                self.assertIn(name, names)
            self.assertNotIn("Resources/Watch/Wireless", names)
            for code in LANGUAGES:
                self.assertIn(f"dotcharm/i18n/{code}.json", names)
                self.assertIn(f"Resources/{code}.lproj/Localizable.strings", names)
            self.assertEqual(tar.extractfile("Resources/version").read(), b"1.2.3\n")
            for item in tar:
                self.assertTrue(item.isfile() or item.isdir())
                self.assertEqual((item.uid, item.gid, item.mtime, item.uname, item.gname), (0, 0, 0, "", ""))
                self.assertEqual(item.mode, 0o755 if item.isdir() or item.name.startswith("Helpers/") else 0o644)
                if item.isfile():
                    self.assertNotIn(b"EXCLUDED", tar.extractfile(item).read())
        (self.app / "run.py").chmod(0o755)
        os.utime(self.app / "run.py", (123, 123))
        self.out = self.root / "another"
        self.build()
        self.assertEqual((self.out / ARCHIVE).read_bytes(), data)

    def test_wireless_requires_all_three_public_files(self):
        script = self.app / "pack-watch.sh"
        with script.open("a") as stream:
            stream.write('mkdir "$1/Resources/Watch/Wireless"\n')
        self.build(fail=True)
        self.assertFalse(list(self.out.iterdir()))
        with script.open("a") as stream:
            stream.write('for f in firmware partitions public; do\n'
                         '  echo data > "$1/Resources/Watch/Wireless/$f.bin"\ndone\n')
        self.build()
        with tarfile.open(self.out / ARCHIVE) as tar:
            self.assertIn("Resources/Watch/Wireless/public.bin", tar.getnames())

    def test_refuse_links_or_existing_outputs(self):
        source = self.app / "run.py"
        for link in (os.symlink, os.link):
            source.unlink()
            link(self.app / "bootstrap.py", source)
            self.build(fail=True)
            self.assertFalse(list(self.out.iterdir()))
        source.unlink()
        self.write("linux/run.py")
        for output in (self.out / ARCHIVE, self.out / (ARCHIVE + ".sha256")):
            output.write_text("existing")
            self.build(fail=True)
            self.assertEqual(list(self.out.iterdir()), [output])
            self.assertEqual(output.read_text(), "existing")
            output.unlink()

    def test_bad_version_and_late_checksum_collision(self):
        for version in ("1.2", "1.02.3", "1.2.3-beta", "1234567890.2.3"):
            self.build(version, fail=True)
        with (self.app / "pack-watch.sh").open("a") as stream:
            stream.write(f'echo existing > "$1/../../{ARCHIVE}.sha256"\n')
        self.build(fail=True)
        self.assertFalse((self.out / ARCHIVE).exists())
        self.assertEqual((self.out / (ARCHIVE + ".sha256")).read_text(), "existing\n")

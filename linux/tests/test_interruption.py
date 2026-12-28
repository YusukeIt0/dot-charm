"""Send Ctrl-C only to the foreground group of a private installer fixture."""
import os
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time
import unittest


CHILD = """
from pathlib import Path
import time
try:
    Path("pending").touch()
    time.sleep(10)
except KeyboardInterrupt:
    time.sleep(0.6)
    Path("restarted").touch()
    Path("pending").unlink()
    raise SystemExit(130)
"""

PARENT = """
import sys
sys.path.insert(0, sys.argv[1])
import bootstrap
try:
    raise SystemExit(bootstrap.activate([sys.executable, "-I", "-B", "-c", sys.argv[2]]))
except KeyboardInterrupt:
    raise SystemExit(130)
"""


HANGUP = """
import os, sys, time
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, sys.argv[1])
import run
from dotcharm.host.upgrade import Upgrade
from dotcharm.paths import Layout

home = Path.cwd()
root = home / ".local/share/dot-charm"
old = root / ("build-" + "a"*32)
stage = root / "stage/bundle"
os.environ.clear()
os.environ["HOME"] = str(home)
root.mkdir(mode=0o700, parents=True)
for path, version in ((old, "1.0.0"), (stage, "1.1.0")):
    (path / "Resources").mkdir(parents=True)
    (path / "Resources/version").write_text(version + chr(10))
(root / "current").symlink_to(old.name)
layout = Layout(stage, home, home / ".config")
from dotcharm.host.installation import Installation
Installation(layout).bind(True)

def resume(bundle):
    Path("switching").touch()
    time.sleep(0.8)
    Path("running").write_text(bundle.name)

with (patch.object(Layout, "current", return_value=layout),
      patch("dotcharm.host.upgrade.server.installed", return_value=False),
      patch("dotcharm.host.upgrade.packages.prepare"),
      patch("dotcharm.host.upgrade.check"),
      patch("run.Client") as client,
      patch.object(Upgrade, "_start", side_effect=resume)):
    client.return_value.request.return_value = {}
    run.run(["_install", "1.1.0", "update"])
    client.return_value.quiesce.assert_called_once()
assert Path("running").read_text() == (root / "current").resolve().name
assert not (root / "pending").exists()
"""


class Interruption(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "linux" and os.getuid() != 0, "Linux user launcher")
    def test_terminal_hangup_during_handoff(self):
        with TemporaryDirectory() as temp:
            command = [sys.executable, "-I", "-B", "-c", HANGUP, Path(__file__).resolve().parents[1]]
            with subprocess.Popen(command, cwd=temp, start_new_session=True) as process:
                end = time.monotonic() + 8
                while not (Path(temp) / "switching").exists() and time.monotonic() < end:
                    if process.poll() is not None:
                        break
                    time.sleep(0.02)
                self.assertTrue((Path(temp) / "switching").exists())
                os.killpg(process.pid, signal.SIGHUP)
                self.assertEqual(process.wait(timeout=8), 0)

    def test_wait_for_a_slow_rollback(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            command = [sys.executable, "-I", "-B", "-c", PARENT, Path(__file__).resolve().parents[1], CHILD]
            with subprocess.Popen(command, cwd=temp, start_new_session=True) as process:
                end = time.monotonic() + 8
                while not (root / "pending").exists() and time.monotonic() < end:
                    time.sleep(0.02)
                self.assertTrue((root / "pending").exists())
                os.killpg(process.pid, signal.SIGINT)
                self.assertEqual(process.wait(timeout=8), 130)
            self.assertTrue((root / "restarted").exists())
            self.assertFalse((root / "pending").exists())

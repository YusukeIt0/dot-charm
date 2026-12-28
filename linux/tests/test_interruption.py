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


class Interruption(unittest.TestCase):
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

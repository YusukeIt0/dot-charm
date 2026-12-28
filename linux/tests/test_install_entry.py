"""Feed install.sh to Bash with a local Linux download and launcher."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest


INSTALLER = Path(__file__).resolve().parents[2] / "install.sh"
URL = "https://raw.githubusercontent.com/YusukeIt0/dot-charm/main/linux/bootstrap.py"

# The installer fixes PATH. Functions stay in the shell reading the pipe.
STUBS = r"""
record() { echo "$1" >> "$FIXTURE/events"; }
uname() {
    case "$1" in
        -s) echo "$SYSTEM" ;;
        -m) echo "$MACHINE" ;;
        *) return 90 ;;
    esac
}
sudo() { record sudo; return 91; }
mktemp() {
    [[ $# == 2 && $1 == -d && $2 == /tmp/dot-charm.XXXXXXXX ]] || return 92
    record stage
    command mktemp -d "$FIXTURE/scratch/dot-charm.XXXXXXXX"
}
curl() {
    record download
    [[ $1 == -qfsS && $2 == --proto && $3 == '=https' ]] || return 93
    while [[ $# -gt 3 ]]; do shift; done
    [[ $1 == --output && $2 == "$FIXTURE/scratch/dot-charm."????????/bootstrap.py &&
       $3 == "$URL" ]] || return 94
    # A failed transfer can still leave a file. It must never be executed.
    cp "$FIXTURE/payload" "$2"
    return "$CURL_STATUS"
}
python_stub() {
    record launch
    [[ $# == 3 && $1 == -I && $2 == -B && $3 == "$work/bootstrap.py" ]] || return 95
    cmp -s "$FIXTURE/payload" "$3" || return 96
    return "$PYTHON_STATUS"
}
"""


class LinuxEntry(unittest.TestCase):
    def exercise(self, status, events=(), *, truncated=False, python=True, **options):
        script = INSTALLER.read_text()
        # Only substitute the read-only UID and absolute interpreter in this
        # in-memory copy. No executable fixture or actual Python is needed.
        self.assertIn("$EUID", script)
        self.assertEqual(script.count("/usr/bin/python3"), 2)
        script = script.replace("$EUID", "$TEST_UID")
        script = script.replace("-x /usr/bin/python3", '-x "$INTERPRETER"')
        script = script.replace("/usr/bin/python3", "python_stub")
        if truncated:
            script = script[:script.index("  export LC_ALL=C")]
        with TemporaryDirectory() as name:
            root = Path(name)
            (root / "events").touch()
            (root / "payload").write_bytes(b"fixture only")
            scratch = root / "scratch"
            scratch.mkdir()
            home = root / "unused home"
            env = dict(FIXTURE=name, HOME=str(home), URL=URL, SYSTEM="Linux", MACHINE="x86_64",
                       TEST_UID="1000", INTERPRETER="/bin/bash" if python else str(root / "missing"),
                       CURL_STATUS="0", PYTHON_STATUS="0") | options
            result = subprocess.run(["/bin/bash", "-s"], input=STUBS + script, cwd=root, env=env,
                                    text=True, capture_output=True, timeout=10)
            self.assertEqual(result.returncode, status, result.stderr)
            self.assertEqual((root / "events").read_text().splitlines(), list(events))
            self.assertFalse(home.exists())
            self.assertFalse(list(scratch.iterdir()))

    def test_launch_and_forward_exit_code(self):
        for status in (0, 7):
            with self.subTest(status=status):
                self.exercise(status, ["stage", "download", "launch"], PYTHON_STATUS=str(status))

    def test_reject_unsupported_hosts_before_download(self):
        for changes in (dict(MACHINE="aarch64"), dict(SYSTEM="FreeBSD"), dict(TEST_UID="0"), dict(python=False)):
            with self.subTest(changes=changes):
                self.exercise(1, **changes)

    def test_truncated_pipe_never_runs_the_complete_linux_branch(self):
        self.exercise(2, truncated=True)

    def test_failed_transfer_never_launches(self):
        self.exercise(22, ["stage", "download"], CURL_STATUS="22")

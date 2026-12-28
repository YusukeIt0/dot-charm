"""Run the pull request checks without touching the local watch build."""
from argparse import ArgumentParser
from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from check_build import check_build

ROOT = Path(__file__).resolve().parents[1]
FONT_URL = ("https://raw.githubusercontent.com/notofonts/noto-cjk/"
            "523d033d6cb47f4a80c58a35753646f5c3608a78/"
            "Sans/OTF/Japanese/NotoSansCJKjp-Medium.otf")
FONT_SHA256 = "dd523e580e3413c480b2d701bf64e534c20f8419e3cfb6a44c2bdcd8d2a6c052"


def stage_sources(dest):
    # Include new local tests before they are committed. Skip ignored assets,
    # generated headers, personal builds and the entire recovery directory.
    files = subprocess.check_output([
        "git", "ls-files", "-z", "--cached", "--others", "--exclude-standard",
        "--", "include", "src", "tools", "tests", "platformio.ini", "partitions.csv", "wireless.csv",
    ], cwd=ROOT)
    for name in files.split(b"\0"):
        if not name:
            continue
        source = ROOT / os.fsdecode(name)
        if source.is_symlink():
            raise ValueError(f"Refusing a source symlink: {source.relative_to(ROOT)}")
        if source.is_file():
            target = dest / source.relative_to(ROOT)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)


def get_font(work, local):
    path = local or work / "NotoSansCJKjp-Medium.otf"
    if not local:
        subprocess.run(["curl", "--fail", "--silent", "--show-error", "--location",
                        "--max-time", "90", "--retry", "2", "--output", path, FONT_URL],
                       check=True)
    if sha256(path.read_bytes()).hexdigest() != FONT_SHA256:
        raise ValueError("Expected Noto Sans CJK JP Medium 2.004 with the pinned checksum")
    return path.resolve()


def run(work, *args):
    print("+", *args, flush=True)
    subprocess.run(args, cwd=work, check=True)


def verify(work, local):
    run(ROOT / "linux", sys.executable, "-m", "unittest", "discover", "-v", "-s", "tests")
    stage_sources(work)
    native = sorted((work / "tests").rglob("*.cpp"))
    if not native:
        raise ValueError("No native test programs discovered")
    run(work, sys.executable, "-m", "unittest", "discover", "-v", "-s", "tests")
    font = get_font(work, local)
    run(work, sys.executable, "tools/prepare.py", "--font", font)
    if (work / ".runtime/atlas.bin").stat().st_size:
        raise ValueError("A public build must use the built-in companion")
    binary = work / ".runtime/native-test"
    for case in native:
        run(work, os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra",
            "-Werror", "-Iinclude", case.relative_to(work), "-lz", "-o", binary)
        run(work, binary)
    run(work, sys.executable, "-m", "platformio", "run", "-e", "stopwatch")
    check_build(work)
    run(work, sys.executable, "-m", "platformio", "run", "-e", "wireless")
    run(work, sys.executable, "tools/watch_update.py", ".pio/build/wireless")
    print(f"Passed {len(native)} native programs and public firmware checks")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--font", type=Path, help="Use a verified local copy instead of downloading")
    parser.add_argument("--linux-watch", action="store_true",
                        help="Test a disposable USB companion bundle with the public firmware")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="dot-charm-checks-") as folder:
        verify(Path(folder), args.font)
        if args.linux_watch:
            run(ROOT, "bash", "linux/check-watch.sh", Path(folder).resolve())

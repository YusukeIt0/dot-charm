"""Exercise a local, public test archive in a disposable, unprivileged Linux home."""
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import bootstrap
from dotcharm.host import packages, server
from dotcharm.paths import Layout


def run(archive, desktop):
    bootstrap.check_host()
    layout = Layout.current()
    if server.installed(layout) or packages.missing(desktop):
        raise SystemExit("Use a clean test account with the required packages already installed")
    with tarfile.open(archive) as source:
        version = source.extractfile("Resources/version").read().decode().strip()
    assert bootstrap.number(version) > (0, 0, 0)
    digest = sha256(archive.read_bytes()).hexdigest()
    if digest != Path(str(archive) + ".sha256").read_text().split()[0]:
        raise SystemExit("Local archive digest does not match")
    url = f"https://github.com/{bootstrap.REPO}/releases/download/linux-v{version}/{bootstrap.ASSET}"
    preview = version == bootstrap.INITIAL_PREVIEW
    listing = [dict(tag_name="linux-v" + version, draft=False, prerelease=preview, assets=[
        dict(name=bootstrap.ASSET, browser_download_url=url, digest="sha256:" + digest)])]

    def download(address, output, limit):
        if address == bootstrap.RELEASES:
            output.write(json.dumps(listing).encode())
            return
        assert address == url and archive.stat().st_size <= limit
        with archive.open("rb") as source:
            shutil.copyfileobj(source, output)
        return digest

    command = layout.home / ".local/bin/dot-charm"
    current = layout.home / ".local/share/dot-charm/current"

    def cli(*args):
        return subprocess.run([command, *args], check=True, capture_output=True, timeout=30).stdout

    with patch.object(bootstrap, "download", download):
        assert bootstrap.run([]) == 0
        assert (current / "server").exists() != desktop
        assert (layout.config / "autostart/dot-charm.desktop").exists() == desktop
        first = current.resolve(strict=True)
        try:
            cli("language", "ja")
            cli("stop")
            before = cli("status")
            assert b"ja" in before
            state = layout.root / "session.json"
            original = state.read_bytes()
            assert json.loads(original)["stopped"]
            assert bootstrap.run(["update"]) == 3
            # Same implementation with earlier metadata, keeping the actual
            # service running while the new bundle replaces this fixture.
            (first / "Resources/version").write_text("0.0.0\n")
            assert bootstrap.run(["update"]) == 0
            assert first != current.resolve(strict=True)
            assert cli("status") == before
            cli("quit")
            assert cli("status") == before
            assert state.read_bytes() == original
            cli("_uninstall")
            assert not os.path.lexists(command) and not os.path.lexists(current)
            assert state.read_bytes() == original
        finally:
            if command.exists():
                cli("quit")
    print("Verified", "desktop" if desktop else "server", version, digest)


if __name__ == "__main__":
    if not __debug__ or len(sys.argv) != 3 or sys.argv[2] not in ("desktop", "server"):
        raise SystemExit("Use python3 tests/bundle_lifecycle.py ARCHIVE desktop|server")
    archive = Path(sys.argv[1]).resolve(strict=True)
    desktop = sys.argv[2] == "desktop"
    os.umask(0o077)
    with TemporaryDirectory() as home:
        os.environ.clear()
        os.environ.update(HOME=home, PATH="/usr/bin:/bin", LANG="C.UTF-8")
        if desktop:
            os.environ["XDG_CURRENT_DESKTOP"] = "GNOME"
        run(archive, desktop)

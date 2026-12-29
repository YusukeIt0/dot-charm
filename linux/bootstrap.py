"""Standalone, unprivileged Linux installer. Run with /usr/bin/python3 -I -B."""
import gzip
import grp
from hashlib import sha256
from http.client import HTTPException
from io import BytesIO
import json
import os
from pathlib import Path
import platform
import pwd
import re
import shutil
import signal
import stat
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, build_opener
import zlib


REPO = "YusukeIt0/dot-charm"
RELEASES = f"https://api.github.com/repos/{REPO}/releases?per_page=100"
ASSET = "Dot-charm-linux-x86_64.tar.gz"
INITIAL_PREVIEW = "0.1.0"
VERSION = r"(?:0|[1-9][0-9]{0,8})(?:\.(?:0|[1-9][0-9]{0,8})){2}"
MAX_DOWNLOAD = 256 << 20
MAX_EXPANDED = 512 << 20
MAX_ENTRIES = 4096


class Error(Exception):
    pass


def check_host():
    if sys.platform != "linux" or platform.machine() != "x86_64" or sys.version_info < (3, 12):
        raise Error("Linux x86-64 with Python 3.12 or later is required.")
    if not os.getuid() or os.getuid() != os.geteuid():
        raise Error("Run the installer as your regular user, without sudo.")
    release = platform.freedesktop_os_release()
    system, version = release.get("ID"), release.get("VERSION_ID", "")
    if ((system == "ubuntu" and version in ("24.04", "26.04"))
            or (system == "debian" and version == "13")
            or (system == "linuxmint" and re.fullmatch(r"22(?:\.[0-9]+)?", version)
                and "ubuntu" in release.get("ID_LIKE", "").split())):
        return
    raise Error("Use Ubuntu 24.04 or 26.04, Ubuntu-based Linux Mint 22.x, or Debian 13.")


class ReleaseRedirects(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        target = urlsplit(newurl)
        if (req.full_url == RELEASES or target.scheme != "https" or
                target.netloc not in ("release-assets.githubusercontent.com", "objects.githubusercontent.com")):
            raise Error("Unexpected GitHub redirect.")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def download(url, output, limit):
    digest = sha256()
    try:
        with build_opener(ReleaseRedirects).open(url, timeout=30) as response:
            while data := response.read(1 << 20):
                limit -= len(data)
                if limit < 0:
                    raise Error("The GitHub download exceeds the size limit.")
                digest.update(data)
                output.write(data)
    except (HTTPException, OSError):
        raise Error("Download failed. Check your connection, free space and GitHub Releases.") from None
    return digest.hexdigest()


def number(version):
    return tuple(map(int, version.split(".")))


def latest():
    data = BytesIO()
    download(RELEASES, data, 8 << 20)
    releases = json.loads(data.getvalue())
    if not isinstance(releases, list) or any(not isinstance(r, dict) for r in releases):
        raise Error("Unexpected GitHub Releases response.")
    linux = {}
    for release in releases:
        tag = release.get("tag_name")
        if (release.get("draft") is not False or not isinstance(tag, str)
                or not re.fullmatch("linux-v" + VERSION, tag)):
            continue
        version = tag.removeprefix("linux-v")
        preview = release.get("prerelease")
        if preview is not False and not (preview is True and version == INITIAL_PREVIEW):
            continue
        if version in linux:
            raise Error("Duplicate Linux release.")
        linux[version] = release
    if not linux:
        raise Error("No installable Dot charm release for Linux is available.")
    # A stable release always wins. Never fall back on a bad asset or checksum.
    stable = [v for v, release in linux.items() if not release["prerelease"]]
    version = max(stable, key=number) if stable else INITIAL_PREVIEW
    url = f"https://github.com/{REPO}/releases/download/linux-v{version}/{ASSET}"
    assets = linux[version].get("assets")
    if not isinstance(assets, list):
        raise Error("Missing Linux release assets.")
    matches = [a for a in assets if isinstance(a, dict) and a.get("name") == ASSET]
    if len(matches) != 1 or matches[0].get("browser_download_url") != url:
        raise Error("Missing or unexpected Linux release asset.")
    digest = matches[0].get("digest")
    if not isinstance(digest, str) or not re.fullmatch("sha256:[0-9a-f]{64}", digest):
        raise Error("Missing or invalid Linux release checksum.")
    return version, url, digest[7:]


def private_group(gid):
    try:
        user = pwd.getpwuid(os.getuid())
        group = grp.getgrgid(gid)
    except KeyError:
        return False
    return (user.pw_gid == gid and user.pw_name == group.gr_name
            and not set(group.gr_mem).difference({user.pw_name})
            and not any(p.pw_gid == gid and p.pw_uid != user.pw_uid for p in pwd.getpwall()))


def destination(*, create=True):
    home = Path(os.environ.get("HOME", ""))
    if not home.is_absolute():
        raise Error("Check your home directory.")
    root = home / ".local/share/dot-charm"
    for path in (home / ".local", root.parent, root):
        if create:
            path.mkdir(mode=0o700, exist_ok=True)
        elif not os.path.lexists(path):
            break
        info = path.lstat()
        if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid():
            raise Error(f"Expected an owned directory at {path}.")
        if path == root and info.st_mode & 0o077:
            raise Error(f"Restrict {path} to its owner (mode 0700).")
        if info.st_mode & 0o002 or (info.st_mode & 0o020 and not private_group(info.st_gid)):
            raise Error(f"Remove group and other write access from {path} (chmod go-w).")
    return root


def bundle_version(bundle):
    resources = bundle / "Resources"
    path = resources / "version"
    if bundle.is_symlink() or resources.is_symlink():
        raise Error("Unexpected installation directory.")
    info = path.lstat()
    if stat.S_ISREG(info.st_mode) and info.st_size <= 30:
        value = path.read_bytes().decode("ascii")
        if re.fullmatch(VERSION + "\n", value):
            return value[:-1]
    raise Error("Cannot verify the Dot charm version.")


def installed(root):
    current = root / "current"
    if not os.path.lexists(current):
        return None
    target = os.readlink(current) if current.is_symlink() else ""
    if not re.fullmatch("build-[0-9a-f]{32}", target):
        raise Error("Unexpected installation. Check ~/.local/share/dot-charm/current.")
    return bundle_version(root / target)


class LimitedGzip(gzip.GzipFile):
    # Bound even tar metadata and padding, before tarfile parses it.
    def read(self, size):
        data = super().read(size)
        if self.tell() > MAX_EXPANDED:
            raise Error("The Linux package exceeds the unpacked size limit.")
        return data


def unpack(archive, bundle, version):
    bundle.mkdir(mode=0o700)
    seen = set()
    roots = set()
    with LimitedGzip(archive, "rb") as source, tarfile.open(fileobj=source, mode="r|") as package:
        for member in package:
            name = member.name
            parts = name.split("/")
            folder = parts[0] in ("Helpers", "Resources", "dotcharm")
            if (not name.isprintable() or "\\" in name or any(p in ("", ".", "..") for p in parts)
                    or (not folder and name not in ("bootstrap.py", "run.py"))
                    or (len(parts) == 1 and folder != member.isdir())
                    or member.type not in (tarfile.REGTYPE, tarfile.AREGTYPE, tarfile.DIRTYPE)
                    or member.sparse is not None or name in seen or len(seen) >= MAX_ENTRIES
                    or not 0 <= member.size <= MAX_EXPANDED or (member.isdir() and member.size)):
                raise Error("Invalid entry in the Linux package.")
            seen.add(name)
            path = bundle / name
            if member.isdir():
                path.mkdir(mode=0o700, parents=True, exist_ok=True)
                continue
            roots.add(parts[0])
            path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            with package.extractfile(member) as src, path.open("xb") as dest:
                shutil.copyfileobj(src, dest)
            path.chmod(0o700 if len(parts) == 2 and parts[0] == "Helpers" else 0o600)
        while source.read(1 << 20):
            pass  # Check the gzip trailer, including the CRC.
    required = {"run.py", "bootstrap.py", "Helpers", "Resources", "dotcharm"}
    if roots != required or bundle_version(bundle) != version:
        raise Error("Incomplete package or wrong Dot charm version.")


def run(args):
    # Desktop consent is tied to the exact release shown in its dialog.
    expected = None
    if len(args) == 3 and args[0] == "update":
        expected, args = args[1:], ["update"]
    if args not in ([], ["update"]):
        raise Error("Usage: bootstrap.py [update]")
    check_host()
    root = destination(create=False)
    current = installed(root)
    pending = (root / "pending").exists()
    if args and not current and not pending:
        raise Error("Install Dot charm before requesting an update.")
    version, url, digest = latest()
    if expected is not None and expected != [version, digest]:
        return 4
    if current and number(current) > number(version):
        raise Error("A newer version of Dot charm is installed. Refusing to downgrade.")
    if current == version and not pending:
        print(f"Dot charm {version} is already up to date.")
        return 3 if args else 0
    print(f"Downloading Dot charm {version} for Linux…", flush=True)
    with TemporaryDirectory(dir=destination(), prefix=".install-") as work:
        archive = Path(work) / ASSET
        bundle = Path(work) / "bundle"
        with archive.open("xb") as output:
            if download(url, output, MAX_DOWNLOAD) != digest:
                raise Error("The download does not match the release checksum.")
        unpack(archive, bundle, version)
        command = ["/usr/bin/python3", "-I", "-B", str(bundle / "run.py"), "_install", version, *args]
        return activate(command)


def activate(command):
    # The terminal sends SIGINT to both processes. subprocess.run would
    # kill the child before it could switch back and restart the service.
    with subprocess.Popen(command) as child:
        try:
            return child.wait()
        except KeyboardInterrupt:
            child.wait()
            raise


if __name__ == "__main__":
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    os.umask(0o077)
    try:
        sys.exit(run(sys.argv[1:]))
    except Error as exc:
        print(f"Dot charm: {exc}", file=sys.stderr)
        sys.exit(1)
    except (OSError, ValueError, EOFError, tarfile.TarError, zlib.error, RecursionError):
        print("Dot charm: Cannot verify the package or installation directory.", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)

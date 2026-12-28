"""Assemble the Linux release from public inputs with stable tar and gzip metadata."""
import gzip
from hashlib import sha256
import os
from pathlib import Path
import sys
import tarfile

LINUX = Path(__file__).resolve().parent
sys.path.insert(0, str(LINUX))
from dotcharm.protocol import LANGUAGES


def inputs(stage):
    # Never copy a working tree, user config, build cache or recovery directory.
    bundle = stage / "bundle"
    files = {"run.py": LINUX / "run.py", "bootstrap.py": LINUX / "bootstrap.py",
             "Resources/version": stage / "version",
             "Resources/dot-charm.svg": LINUX.parent / "assets/readme/icon.svg",
             "dotcharm/desktop/style.css": LINUX / "dotcharm/desktop/style.css"}
    for subdir in ("", "cli", "core", "desktop", "host", "i18n", "service"):
        folder = LINUX / "dotcharm" / subdir
        for path in [folder / "__init__.py", *folder.glob("*.py")]:
            if path.stem.isascii() and path.stem.isidentifier():
                files[path.relative_to(LINUX).as_posix()] = path
    for code in LANGUAGES:
        strings = f"Resources/{code}.lproj/Localizable.strings"
        overlay = f"dotcharm/i18n/{code}.json"
        files[strings] = LINUX.parent / "mac" / strings
        files[overlay] = LINUX / overlay
    for name in ("charm-dot", "charm-network", "charm-speech", "charm-speech-avx2", "charm-watch", "esptool"):
        files[f"Helpers/{name}"] = bundle / "Helpers" / name
    for name in ("LICENSE", "Unicode-LICENSE.txt", "DotNotices.txt", "NetworkNotices.txt",
                 "SpeechNotices.txt", "WatchNotices.txt", "Watch/Noto-LICENSE", "Watch/esptool-LICENSE",
                 "Watch/bootloader.bin", "Watch/firmware.bin", "Watch/partitions.bin", "Watch/font.bin"):
        files[f"Resources/{name}"] = bundle / "Resources" / name
    wireless = bundle / "Resources/Watch/Wireless"
    if os.path.lexists(wireless):
        for name in ("firmware.bin", "partitions.bin", "public.bin"):
            files[f"Resources/Watch/Wireless/{name}"] = wireless / name
    return files


def write_archive(destination, files):
    folders = {str(p) for name in files for p in Path(name).parents if p != Path(".")}
    with destination.open("xb") as raw, gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as compressed:
        with tarfile.open(fileobj=compressed, mode="w|", format=tarfile.USTAR_FORMAT) as archive:
            for name in sorted(folders | files.keys()):
                item = tarfile.TarInfo(name)
                if name in folders:
                    item.type, item.mode = tarfile.DIRTYPE, 0o755
                    archive.addfile(item)
                    continue
                path = files[name]
                if path.resolve() != path or not path.is_file() or path.stat().st_nlink != 1:
                    raise ValueError(f"Expected an independent regular file for {name}")
                item.mode = 0o755 if name.startswith("Helpers/") else 0o644
                item.size = path.stat().st_size
                with path.open("rb") as source:
                    archive.addfile(item, source)


def publish(stage, destination):
    archive = stage / destination.name
    write_archive(archive, inputs(stage))
    digest = sha256()
    with archive.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            digest.update(chunk)
    checksum = stage / (archive.name + ".sha256")
    checksum.write_text(f"{digest.hexdigest()}  {archive.name}\n", encoding="ascii")
    # Stage on the output filesystem so neither completed file can replace an existing one.
    os.link(archive, destination)
    try:
        os.link(checksum, destination.parent / checksum.name)
    except BaseException:
        if destination.samefile(archive):
            destination.unlink()
        raise


if __name__ == "__main__":
    publish(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))

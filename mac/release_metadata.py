"""Stage and verify the signed Sparkle feed for the final Mac disk image."""
from argparse import ArgumentParser
from base64 import b64decode, b64encode
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

DOWNLOAD = "https://github.com/YusukeIt0/dot-charm/releases/download"
FEED = DOWNLOAD + "/mac-updates/appcast.xml"
NS = "{http://www.andymatuschak.org/xml-namespaces/sparkle}"
# Only the tools from the pinned 2.11.0 archive in sparkle.sh may receive the seed.
TOOLS = {
    "generate_appcast": "3338899b79b5f6794614e97ef776e7321ab550ffaf2e53fd483057bc8090ecd4",
    "sign_update": "43c249771bafc3aa581228abae00731a012d324691b8292860896635050be76b",
}


def digest(path):
    h = sha256()
    with path.open("rb") as file:
        for chunk in iter(lambda: file.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def check_app(app):
    info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    if (app.name != "Dot charm.app" or info["CFBundleIdentifier"] != "app.tripsurf.dotcharm.mac"
            or info["SUFeedURL"] != FEED or info["LSMinimumSystemVersion"] != "14.0"
            or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", info["CFBundleShortVersionString"])
            or not re.fullmatch(r"[1-9][0-9]*", info["CFBundleVersion"])):
        raise ValueError("Unexpected Mac app, feed, minimum OS or version")
    for flag in ("SURequireSignedFeed", "SURequireFeedBundleIdentifier",
                 "SUVerifyUpdateBeforeExtraction", "SUEnableAutomaticChecks"):
        if info[flag] is not True:
            raise ValueError(f"Expected {flag} to be enabled")
    for flag in ("SUAllowsAutomaticUpdates", "SUAllowsPackageUpdates", "SUAllowsKeyRotationBeforeExtraction"):
        if info[flag] is not False:
            raise ValueError(f"Expected {flag} to be disabled")
    if info["SUSignedFeedFailureExpirationInterval"] != 0:
        raise ValueError("Unexpected signed feed policy")
    return info


def signing_input(public):
    if sys.stdin.isatty():
        raise ValueError("Supply the Sparkle seed through a private pipe")
    encoded = sys.stdin.buffer.read(128).rstrip(b"\r\n")
    try:
        raw = b64decode(encoded, validate=True)
        key = Ed25519PrivateKey.from_private_bytes(raw)
    except ValueError:
        raise ValueError("Expected one base64 Ed25519 seed") from None
    expected = key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    if b64encode(expected).decode() != public:
        raise ValueError("Signing key does not match the Mac app")
    return b64encode(raw) + b"\n"


def check_feed(feed, info, dmg):
    channel, = ET.parse(feed).findall("channel")
    item, = channel.findall("item")
    enclosure, = item.findall("enclosure")
    version = info["CFBundleShortVersionString"]
    if (channel.findtext(NS + "bundleIdentifier") != info["CFBundleIdentifier"]
            or item.findtext(NS + "version") != info["CFBundleVersion"]
            or item.findtext(NS + "shortVersionString") != version
            or item.findtext(NS + "minimumSystemVersion") != info["LSMinimumSystemVersion"]
            or enclosure.get("url") != f"{DOWNLOAD}/mac-v{version}/{dmg.name}"
            or enclosure.get("length") != str(dmg.stat().st_size)):
        raise ValueError("Sparkle feed does not match the Mac app and disk image")
    return enclosure.attrib[NS + "edSignature"]


def stage(app, dmg, tools, out):
    if os.path.lexists(out):
        raise ValueError("Output directory already exists")
    info = check_app(app)
    version = info["CFBundleShortVersionString"]
    if not dmg.is_file() or dmg.name != f"Dot-charm-{version}.dmg":
        raise ValueError("Expected the final versioned disk image")
    with TemporaryDirectory(dir=out.parent.resolve()) as tmp:
        work = Path(tmp)
        for name, expected in TOOLS.items():
            shutil.copy(tools / name, work / name)
            if digest(work / name) != expected:
                raise ValueError(f"Unexpected Sparkle tool: {name}")
        seed = signing_input(info["SUPublicEDKey"])
        # Isolate Sparkle's extraction cache and never scan adjacent releases.
        env = dict(HOME=tmp, CFFIXED_USER_HOME=tmp, TMPDIR=tmp, PATH="/usr/bin:/bin:/usr/sbin:/sbin")

        def sparkle(tool, *args):
            # Sparkle diagnostics can include input. Do not relay them on any path.
            proc = subprocess.run([work / tool, "--ed-key-file", "-", *args], input=seed,
                                  cwd=work, env=env, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, timeout=180)
            if proc.returncode:
                raise ValueError(f"Sparkle {tool} failed")

        archives = work / "images"
        archives.mkdir()
        shutil.copyfile(dmg, archives / dmg.name)
        feed = work / "appcast.xml"
        sparkle("generate_appcast", "--maximum-deltas", "0", "--download-url-prefix",
                f"{DOWNLOAD}/mac-v{version}/", "-o", feed, archives)
        sparkle("sign_update", "--verify", feed)
        signature = check_feed(feed, info, dmg)
        sparkle("sign_update", "--verify", dmg.absolute(), signature)
        out.mkdir(mode=0o700)
        feed.rename(out / feed.name)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    for arg in ("app", "dmg", "tools", "out"):
        parser.add_argument("--" + arg, type=Path, required=True)
    args = parser.parse_args()
    try:
        stage(args.app, args.dmg, args.tools, args.out)
    except (ValueError, OSError, KeyError, TypeError, ET.ParseError, subprocess.TimeoutExpired) as error:
        sys.exit(f"Cannot stage Mac metadata: {error}")

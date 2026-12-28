"""Exercise the Mac release tools with an unlaunched dummy app and temporary keys."""
from base64 import b64encode
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET

from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

MAC = Path(__file__).resolve().parents[1]
NS = "{http://www.andymatuschak.org/xml-namespaces/sparkle}"


def secret(key):
    return b64encode(key.private_bytes(ser.Encoding.Raw, ser.PrivateFormat.Raw, ser.NoEncryption())) + b"\n"


def exercise(root, tools):
    app = root / "image/Dot charm.app"
    binary = app / "Contents/MacOS/DotCharm"
    binary.parent.mkdir(parents=True)
    shutil.copy("/usr/bin/true", binary)
    key = Ed25519PrivateKey.generate()
    info = plistlib.loads((MAC / "Info.plist").read_bytes())
    info.update(CFBundleShortVersionString="0.1.2", CFBundleVersion="40", SUPublicEDKey=b64encode(
        key.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)).decode())
    plist = app / "Contents/Info.plist"
    plist.write_bytes(plistlib.dumps(info))
    dmg = root / "Dot-charm-0.1.2.dmg"
    subprocess.run(["codesign", "--force", "--sign", "-", app], check=True, stderr=subprocess.DEVNULL)
    subprocess.run([MAC / "package-dmg.sh", app, dmg], check=True)
    image = dmg.read_bytes()

    def generate(dest, signer, success=False):
        result = subprocess.run([sys.executable, MAC / "release_metadata.py", "--app", app, "--dmg", dmg,
                                 "--tools", tools, "--out", dest], input=signer, capture_output=True, timeout=240)
        if signer.strip() in result.stdout + result.stderr:
            raise AssertionError("Signing material reached diagnostics")
        if success and result.returncode:
            raise AssertionError("Release metadata generation failed")
        assert (result.returncode == 0) == success

    rejected = root / "rejected"
    generate(rejected, secret(Ed25519PrivateKey.generate()))
    generate(rejected, b"not-a-valid-key!\n")
    for changes in ({"SURequireSignedFeed": False}, {"SURequireFeedBundleIdentifier": False},
                    {"SUVerifyUpdateBeforeExtraction": False}, {"CFBundleVersion": "41"}):
        plist.write_bytes(plistlib.dumps(dict(info, **changes)))
        generate(rejected, secret(key))
    assert not rejected.exists()
    plist.write_bytes(plistlib.dumps(info))

    out = root / "release"
    generate(out, secret(key), success=True)
    feed = out / "appcast.xml"
    assert list(out.iterdir()) == [feed]
    xml = feed.read_bytes()
    assert secret(key).strip() not in xml
    generate(out, secret(key))
    assert feed.read_bytes() == xml and dmg.read_bytes() == image
    channel = ET.fromstring(xml).find("channel")
    assert channel.findtext(NS + "bundleIdentifier") == info["CFBundleIdentifier"]
    item, = channel.findall("item")
    assert item.findtext(NS + "version") == "40"
    assert item.findtext(NS + "shortVersionString") == "0.1.2"
    assert item.findtext(NS + "minimumSystemVersion") == "14.0"
    enclosure, = item.findall("enclosure")
    url = "https://github.com/YusukeIt0/dot-charm/releases/download/mac-v0.1.2/Dot-charm-0.1.2.dmg"
    assert enclosure.get("url") == url and int(enclosure.get("length")) == len(image)
    signature = enclosure.attrib[NS + "edSignature"]

    def verified(*args):
        result = subprocess.run([tools / "sign_update", "--ed-key-file", "-", "--verify", *args],
                                cwd=root, input=secret(key), capture_output=True, timeout=30)
        return result.returncode == 0

    assert verified(feed) and verified(dmg, signature)
    feed.write_bytes(xml.replace(b"mac-v0.1.2", b"mac-v0.1.3"))
    dmg.write_bytes(image + b"!")
    assert not verified(feed) and not verified(dmg, signature)
    print("Verified Mac feed and disk image, signing key mismatch, stale build, output collision and tampering")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        exercise(Path(tmp), Path(sys.argv[1]).resolve())

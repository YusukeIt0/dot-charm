"""Check a generic C152 update. Optionally stage signed assets, never publish."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
from struct import pack, unpack_from
import sys

if __package__:
    from .check_build import FONT, IMAGES
else:
    from check_build import FONT, IMAGES

STAMP = b"DotCharm/S3OTA1:"
CAPACITY = 0x170000
LOADER = "2a71d69b471e20c2bac7fb469f3c6a807b3ebee780e348e5889db0da849ca363"
TABLE = "434ddb245ea9e513539e7733fffd545cf35cf9e34e6c5739ff6f8014a17bdb4e"


def verify(folder, runtime):
    app = (folder / "firmware.bin").read_bytes()
    font = (runtime / "font.bin").read_bytes()
    if len(font) > IMAGES - FONT:
        raise ValueError("Font overlaps image storage")
    atlas = (runtime / "atlas.bin").read_bytes()
    if sha256((folder / "bootloader.bin").read_bytes()).hexdigest() != LOADER or \
            sha256((folder / "partitions.bin").read_bytes()).hexdigest() != TABLE:
        raise ValueError("Unknown bootloader or wireless layout")
    if not 1024 <= len(app) <= CAPACITY or app[0] != 233 or app[12:14] != b"\x09\0" or \
            app[23] != 1 or sha256(app[:-32]).digest() != app[-32:]:
        raise ValueError("Invalid ESP32-S3 application")
    if len(font) < 17 or font[:16] != sha256(font[16:]).digest()[:16] or font[:16] not in app:
        raise ValueError("Wrong font")
    if app.count(STAMP) != 1 or b"DCC152A1" not in app or (atlas and atlas in app) or any(
            token in app for token in [b"DotCharm/Atlas1:", b"DotCharm/Pair1:", b"DotCharm/Locale:"]):
        raise ValueError("Not a generic C152 update")
    version, = unpack_from("<I", app, app.index(STAMP) + len(STAMP))
    if not version:
        raise ValueError("Missing watch version")
    header = pack("<8sII16s32s", b"DCC152A1", version, len(app), font[:16], sha256(app).digest())
    print(f"Watch build {version}: {len(app)} bytes, {CAPACITY - len(app)} free per slot")
    return version, app, header


def stage(folder, public, version, app, header):
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    key = serialization.load_pem_private_key(sys.stdin.buffer.read(8192), password=None)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(key.curve, ec.SECP256R1):
        raise ValueError("Expected the dedicated P-256 watch signer")
    verifier = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), public.read_bytes())
    signature = key.sign(header, ec.ECDSA(hashes.SHA256()))
    verifier.verify(signature, header, ec.ECDSA(hashes.SHA256()))
    folder.mkdir(mode=0o700)
    (folder / f"c152-{version}.bin").write_bytes(app)
    (folder / "c152.v1").write_bytes(header + signature)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--public", type=Path)
    args = parser.parse_args()
    if bool(args.stage) != bool(args.public):
        parser.error("Signing requires both --stage and --public")
    result = verify(args.folder, Path(__file__).resolve().parents[1] / ".runtime")
    if args.stage:
        stage(args.stage, args.public, *result)

"""Exercise the watch release path with disposable keys and a compiled public app."""
from hashlib import sha256
from pathlib import Path
from struct import unpack
from subprocess import run, PIPE
import sys
from tempfile import TemporaryDirectory

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec


def test(folder, dest):
    public = dest / "public.bin"
    key = ec.generate_private_key(ec.SECP256R1())
    public.write_bytes(key.public_key().public_bytes(ser.Encoding.X962, ser.PublicFormat.UncompressedPoint))

    def package(source, name, signer):
        return run([sys.executable, Path(__file__).resolve().parents[2] / "tools/watch_update.py",
                    source, "--public", public, "--stage", dest / name],
                   input=signer.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()),
                   stdout=PIPE, stderr=PIPE).returncode == 0

    assert not package(folder, "wrong", ec.generate_private_key(ec.SECP256R1()))
    assert not (dest / "wrong").exists()
    assert package(folder, "ok", key)
    header = (dest / "ok/c152.v1").read_bytes()
    verify = ec.ECDSA(hashes.SHA256())
    key.public_key().verify(header[64:], header[:64], verify)
    magic, version, n, _, digest = unpack("<8sII16s32s", header[:64])
    assert magic == b"DCC152A1" and version > 0 and 64 < len(header) <= 136
    app = (dest / f"ok/c152-{version}.bin").read_bytes()
    assert len(app) == n and sha256(app).digest() == digest
    try:
        key.public_key().verify(header[64:], b"x" + header[1:64], verify)
    except InvalidSignature:
        pass
    else:
        raise AssertionError("modified manifest accepted")
    for file in ["bootloader.bin", "partitions.bin"]:
        (dest / file).write_bytes((folder / file).read_bytes())
    (dest / "firmware.bin").write_bytes(app[:-1])
    assert not package(dest, "broken", key)
    assert not (dest / "broken").exists()
    print("Watch signing, key mismatch, manifest change and truncated payload checks passed")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        test(Path(sys.argv[1]), Path(tmp))

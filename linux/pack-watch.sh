#!/bin/bash
# Build a public installer in isolation. Never read a watch, backup or signing key.
set -euo pipefail
[[ "$(uname -s):$(uname -m)" == Linux:x86_64 && $# == 2 && $1 == /* && $2 == /* ]] ||
  { echo 'Use linux/pack-watch.sh BUNDLE SCRATCH on Linux x86-64 with absolute directories.' >&2; exit 1; }
bundle=$1
cd "$(dirname "$0")/.."
[[ ! -e "$bundle/Resources/Watch" && ! -L "$bundle/Resources/Watch" ]] ||
  { echo 'Use a fresh watch staging directory.' >&2; exit 1; }
mkdir -p "$2"
stage=$(mktemp -d "$2/watch.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT

python3 -B - "$stage" <<'PY'
from hashlib import sha256
from pathlib import Path
import os
import shutil
import sys

sys.path.insert(0, "tools")
from check_build import check_build
from verify import get_font, run, stage_sources
from watch_update import LOADER, verify as verify_wireless

stage = Path(sys.argv[1]).resolve()
out = stage / "Watch"
out.mkdir()
public = os.environ.get("CHARM_WATCH_PUBLIC_KEY")
if public:
    key = Path(public)
    if not key.is_absolute() or not key.is_file() or key.stat().st_size != 65:
        raise SystemExit("Expected an uncompressed C152 public key")
    point = key.read_bytes()
    if len(point) != 65 or point[0] != 4:
        raise SystemExit("Expected an uncompressed C152 public key")

# The watch checks can share their disposable source tree and already built
# public firmware. For standalone builds prepare fresh assets without --sprite.
prepared = os.environ.get("CHARM_FIRMWARE_ROOT")
if prepared:
    root = Path(prepared).resolve(strict=True)
    if not Path(prepared).is_absolute() or root == Path.cwd() or (root / ".git").exists():
        raise SystemExit("Expected an isolated public firmware build directory")
    if (root / "platformio.ini").read_bytes() != Path("platformio.ini").read_bytes():
        raise SystemExit("Unexpected PlatformIO configuration")
else:
    root = stage / "source"
    stage_sources(root)
    cache = os.environ.get("CHARM_DOWNLOADS")
    local = Path(cache, "NotoSansCJKjp-Medium.otf") if cache else None
    font = get_font(root, local if local and local.is_file() else None)
    run(root, sys.executable, "tools/prepare.py", "--font", font)

runtime = root / ".runtime"
atlas = runtime / "atlas.bin"
font = runtime / "font.bin"
if any(not p.is_file() or p.resolve() != p for p in (atlas, font)) or atlas.stat().st_size:
    raise SystemExit("Expected public watch assets prepared without --sprite")

build = root / ".pio/build"
os.environ["PLATFORMIO_BUILD_DIR"] = str(build)

def payload(name):
    folder = build / name
    files = [folder / (part + ".bin") for part in ("bootloader", "firmware", "partitions")]
    if any(path.resolve() != path for path in files):
        raise SystemExit("Unexpected link in firmware build")
    if not all(path.is_file() for path in files):
        run(root, sys.executable, "-m", "platformio", "run", "-e", name)
    return folder

installer = payload("installer")
check_build(root, installer=True)
if sha256((installer / "bootloader.bin").read_bytes()).hexdigest() != LOADER:
    raise SystemExit("Unexpected C152 bootloader")
for path in (installer / "bootloader.bin", installer / "firmware.bin", installer / "partitions.bin", font):
    shutil.copyfile(path, out / path.name)

if public:
    wireless = payload("wireless")
    verify_wireless(wireless, runtime)
    target = out / "Wireless"
    target.mkdir()
    for name in ("firmware.bin", "partitions.bin"):
        shutil.copyfile(wireless / name, target / name)
    (target / "public.bin").write_bytes(point)
PY

(
  cd mac/relay
  export GOOS=linux GOARCH=amd64 GOAMD64=v1
  CHARM_WATCH_PAYLOAD="$stage/Watch" go test -mod=readonly -count=1 ./cmd/watch
  go build -mod=readonly -trimpath -buildvcs=false -ldflags="-s -w" -o "$stage/charm-watch" ./cmd/watch
)

fetch() {
  local dest="$stage/$1"
  if [[ -n "${CHARM_DOWNLOADS:-}" && -f "$CHARM_DOWNLOADS/$1" ]]; then
    cp "$CHARM_DOWNLOADS/$1" "$dest"
  else
    curl -fLsS --proto '=https' --retry 2 --max-time 240 "$2" -o "$dest"
  fi
  printf '%s  %s\n' "$3" "$dest" | sha256sum -c -
}
tool=esptool-v5.7.0-linux-amd64.tar.gz
fetch "$tool" "https://github.com/espressif/esptool/releases/download/v5.7.0/$tool" \
  f35ac7ab299b1fcdcf2a583ef447705dcc2409c48ecf34178bb30587253b042b
tar -xzf "$stage/$tool" -C "$stage" esptool-linux-amd64/{esptool,LICENSE}
install -m 644 "$stage/esptool-linux-amd64/LICENSE" "$stage/Watch/esptool-LICENSE"
fetch font-license.txt https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/LICENSE \
  6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2
install -m 644 "$stage/font-license.txt" "$stage/Watch/Noto-LICENSE"

mkdir -p "$bundle"/{Helpers,Resources}
install -m 755 "$stage/charm-watch" "$stage/esptool-linux-amd64/esptool" "$bundle/Helpers/"
cp -R "$stage/Watch" "$bundle/Resources/"
cat > "$bundle/Resources/WatchNotices.txt" <<'EOF'
Espressif esptool v5.7.0, a separate, unmodified command-line program
https://github.com/espressif/esptool/tree/v5.7.0
See Watch/esptool-LICENSE.

Noto Sans CJK JP Medium 2.004
https://github.com/notofonts/noto-cjk
See Watch/Noto-LICENSE.
EOF

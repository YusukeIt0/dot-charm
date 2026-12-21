#!/bin/bash
# Build-time only. The end user needs neither Python nor a separate USB tool.
set -euo pipefail
contents="$1"
stage="$2"
out="$contents/Resources/Watch"
mkdir -p "$out"
cd "$(dirname "$0")/.."
export PLATFORMIO_BUILD_DIR="$stage/watch-build"
python3 -m platformio run -e installer
python3 -c 'import os; from pathlib import Path; from tools.check_build import check_build; check_build(installer=True, build_root=Path(os.environ["PLATFORMIO_BUILD_DIR"]))'
cp "$PLATFORMIO_BUILD_DIR"/installer/{bootloader,firmware,partitions}.bin .runtime/font.bin "$out/"
(cd mac/relay && CHARM_WATCH_PAYLOAD="$out" go test -mod=readonly -count=1 -run "TestBundledInstall|TestPerOwnerInstallation" ./cmd/watch)

fetch() {
  local dest="$stage/$1"
  if [[ -n "${CHARM_DOWNLOADS:-}" && -f "$CHARM_DOWNLOADS/$1" ]]; then
    cp "$CHARM_DOWNLOADS/$1" "$dest"
  else
    curl -fLsS --retry 2 --max-time 240 "$2" -o "$dest"
  fi
  printf '%s  %s\n' "$3" "$dest" | shasum -a 256 -c -
}

fetch tool.tar.gz https://github.com/espressif/esptool/releases/download/v5.7.0/esptool-v5.7.0-macos-arm64.tar.gz \
  91ed98320f1f591ba9c2895bf3b85bdda1a64542447fc314547dbd67cd43623c
tar -xzf "$stage/tool.tar.gz" -C "$stage" esptool-macos-arm64/{esptool,LICENSE}
cp "$stage/esptool-macos-arm64/esptool" "$contents/Helpers/esptool"
codesign --verify --strict "$contents/Helpers/esptool"
cp "$stage/esptool-macos-arm64/LICENSE" "$out/esptool-LICENSE"
fetch font-license.txt https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/LICENSE \
  6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2
cp "$stage/font-license.txt" "$out/Noto-LICENSE"
cat >> "$contents/Resources/ThirdPartyNotices.txt" <<'EOF'

Espressif esptool v5.7.0, a separate, unmodified command-line program
https://github.com/espressif/esptool/tree/v5.7.0
See Watch/esptool-LICENSE.

Noto Sans CJK JP Medium 2.004
https://github.com/notofonts/noto-cjk
See Watch/Noto-LICENSE.
EOF

# Wireless migration is enabled only for a build carrying the watch verification key.
if [[ -n "${CHARM_WATCH_PUBLIC_KEY:-}" ]]; then
  python3 -m platformio run -e wireless
  python3 tools/watch_update.py "$PLATFORMIO_BUILD_DIR/wireless"
  mkdir "$out/Wireless"
  cp "$PLATFORMIO_BUILD_DIR"/wireless/{firmware,partitions}.bin "$out/Wireless/"
  cp "$CHARM_WATCH_PUBLIC_KEY" "$out/Wireless/public.bin"
  (cd mac/relay && CHARM_WATCH_PAYLOAD="$out" go test -mod=readonly -count=1 -run TestWirelessMigration ./cmd/watch)
fi

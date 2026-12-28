#!/bin/bash
# Check a disposable bundle against the clean firmware built by tools/verify.py.
set -euo pipefail
export CHARM_FIRMWARE_ROOT="${1:?Expected the staged public watch project}"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$(dirname "$0")/.."
export CHARM_WATCH_PUBLIC_KEY="$work/test-public.bin"
# Exercise migration with a throwaway public point. No signing or release jobs.
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:prime256v1 |
  openssl pkey -pubout -outform DER | tail -c 65 > "$CHARM_WATCH_PUBLIC_KEY"
bash linux/pack-watch.sh "$work/bundle" "$work/build"
test -s "$work/bundle/Resources/Watch/Wireless/public.bin"
test -s "$work/bundle/Resources/WatchNotices.txt"
"$work/bundle/Helpers/esptool" version

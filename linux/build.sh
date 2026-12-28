#!/bin/bash
# Build a fresh public bundle. Keep the scratch tree outside the archive.
set -euo pipefail
if [[ $# != 2 || ! $1 =~ ^(0|[1-9][0-9]{0,8})([.](0|[1-9][0-9]{0,8})){2}$ || $2 != /* ]]; then
  echo 'Usage: bash linux/build.sh X.Y.Z /absolute/output' >&2
  exit 2
fi
cd "$(dirname "$0")/.."
export LC_ALL=C
archive="$2/Dot-charm-linux-x86_64.tar.gz"
for file in "$archive" "$archive.sha256"; do
  [[ ! -e "$file" && ! -L "$file" ]] || { echo 'Use a fresh output location.' >&2; exit 1; }
done
mkdir -p "$2"
stage=$(mktemp -d "$2/.dot-charm.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
bash linux/pack-helpers.sh "$stage/bundle" "$stage/build"
bash linux/pack-watch.sh "$stage/bundle" "$stage/build"
printf '%s\n' "$1" > "$stage/version"
python3 -I -B linux/archive.py "$stage" "$archive"

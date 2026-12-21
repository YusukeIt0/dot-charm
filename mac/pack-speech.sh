#!/bin/bash
# Build-time only. The owner receives one app with an offline recognizer.
set -euo pipefail
contents="$1"
stage="$2"
cd "$(dirname "$0")"
version=1.9.6
archive="$stage/whisper.tar.gz"
if [[ -n "${CHARM_DOWNLOADS:-}" && -f "$CHARM_DOWNLOADS/whisper.tar.gz" ]]; then
  cp "$CHARM_DOWNLOADS/whisper.tar.gz" "$archive"
else
  curl -fLsS --retry 2 --max-time 240 "https://codeload.github.com/ggml-org/whisper.cpp/tar.gz/refs/tags/v$version" -o "$archive"
fi
echo "7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445  $archive" | shasum -a 256 -c -
tar -xzf "$archive" -C "$stage"
source="$stage/whisper.cpp-$version"
cmake -S speech -B "$stage/speech-build" -DWHISPER_DIR="$source" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_BUILD_TYPE=Release
cmake --build "$stage/speech-build" --target charm-speech --parallel 4
cp "$stage/speech-build/charm-speech" "$contents/Helpers/"
{
  echo
  echo "whisper.cpp $version (https://github.com/ggml-org/whisper.cpp)"
  cat "$source/LICENSE"
} >> "$contents/Resources/ThirdPartyNotices.txt"

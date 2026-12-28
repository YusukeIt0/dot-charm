#!/bin/bash
# Build one local CPU recognizer with the same pinned source as the Mac app.
set -euo pipefail
if [[ $# != 2 || $1 != /* || $2 != /* ]]; then
  echo "Usage: bash linux/pack-speech.sh /absolute/bundle /absolute/scratch" >&2
  exit 2
fi
bundle=$1
mkdir -p "$2"
stage=$(mktemp -d "$2/speech.XXXXXXXX")
version=1.9.6
archive="$stage/whisper.tar.gz"
if [[ -n "${CHARM_DOWNLOADS:-}" && -f "$CHARM_DOWNLOADS/whisper.tar.gz" ]]; then
  cp "$CHARM_DOWNLOADS/whisper.tar.gz" "$archive"
else
  curl -fLsS --retry 2 --max-time 240 "https://codeload.github.com/ggml-org/whisper.cpp/tar.gz/refs/tags/v$version" -o "$archive"
fi
echo "7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445  $archive" | sha256sum -c -
tar -xzf "$archive" -C "$stage"
source="$stage/whisper.cpp-$version"
cmake -S "$(dirname "$0")/../mac/speech" -B "$stage/build" -DWHISPER_DIR="$source" -DCMAKE_BUILD_TYPE=Release
cmake --build "$stage/build" --target charm-speech --parallel 4
mkdir -p "$bundle/Helpers" "$bundle/Resources"
install -m 755 "$stage/build/charm-speech" "$bundle/Helpers/charm-speech"
{
  echo "whisper.cpp $version (https://github.com/ggml-org/whisper.cpp)"
  cat "$source/LICENSE"
} > "$bundle/Resources/SpeechNotices.txt"

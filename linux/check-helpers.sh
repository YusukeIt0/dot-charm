#!/bin/bash
# Use disposable state. Only the build tools fetch dependencies.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
(cd mac/dot && go test -mod=readonly ./...)
(cd mac/relay && CGO_ENABLED=1 go test -mod=readonly -tags=ts_omit_logtail . ./internal/...)
bash linux/pack-helpers.sh "$work/bundle" "$work/build"
for name in network dot speech speech-avx2; do
  test -x "$work/bundle/Helpers/charm-$name"
done
# A baseline worker without its numerical backend can miss the turn deadline.
dependencies=$(LC_ALL=C ldd "$work/bundle/Helpers/charm-speech")
[[ "$dependencies" == *libopenblas.so.0* && "$dependencies" != *"not found"* ]]
for file in Network Dot Speech; do
  test -s "$work/bundle/Resources/${file}Notices.txt"
done

# Only download a full model for speech changes or an explicit local check.
if [[ ${CHARM_CHECK_AUDIO:-} == 1 ]]; then
  ln -s "$work/bundle" "$work/test-speech"
  python3 - "$work" <<'PY'
from pathlib import Path
import sys
import wave

root = Path(sys.argv[1])
sample, = root.glob('build/speech.*/whisper.cpp-*/samples/jfk.wav')
with wave.open(str(sample)) as source:
    if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, 16000):
        raise SystemExit("Unexpected speech fixture")
    (root / "test.pcm").write_bytes(source.readframes(source.getnframes()))
PY
  (cd mac/relay && CHARM_SPEECH_TEST="$work" go test -mod=readonly -tags=ts_omit_logtail \
    -count=1 -v -run '^(TestSpeechSample|TestLinuxSpeechDurations)$' .)
fi

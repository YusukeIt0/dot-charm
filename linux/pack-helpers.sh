#!/bin/bash
# Build into a private staging directory. No enrollment or user data is required.
set -euo pipefail
[[ "$(uname -s):$(uname -m)" == Linux:x86_64 && $# == 2 && $1 == /* && $2 == /* ]] ||
  { echo 'Use linux/pack-helpers.sh BUNDLE SCRATCH on Linux x86-64 with absolute directories.' >&2; exit 1; }
bundle=$1
stage=$2
cd "$(dirname "$0")/.."
mkdir -p "$bundle"/{Helpers,Resources} "$stage"
cp LICENSE "$bundle/Resources/"
cp mac/Resources/Unicode-LICENSE.txt "$bundle/Resources/"
export CGO_ENABLED=1 GOOS=linux GOARCH=amd64 GOAMD64=v1
(
  cd mac/relay
  go build -tags=ts_omit_logtail -mod=readonly -trimpath -buildvcs=false -ldflags="-s -w" -o "$bundle/Helpers/charm-network" .
  go list -tags=ts_omit_logtail -mod=readonly -deps -f '{{if .Module}}{{if not .Module.Main}}{{.Module.Path}} {{.Module.Dir}}{{end}}{{end}}' . |
    sort -u | while read -r module dir; do
      [[ -n "$module" ]] || continue
      printf '\n%s\n\n' "$module"
      found=0
      for file in "$dir"/LICENSE* "$dir"/NOTICE* "$dir"/COPYING*; do
        [[ -f "$file" ]] || continue
        cat "$file"
        found=1
      done
      [[ $found == 1 ]] || { echo "Missing license for $module" >&2; exit 1; }
    done > "$bundle/Resources/NetworkNotices.txt"
)
bash mac/pack-dot.sh "$bundle"
bash linux/pack-speech.sh "$bundle" "$stage"

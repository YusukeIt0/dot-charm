#!/bin/bash
# Use disposable state. Only the build tools fetch dependencies.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
(cd mac/dot && go test -mod=readonly ./...)
(cd mac/relay && CGO_ENABLED=1 go test -mod=readonly -tags=ts_omit_logtail . ./internal/...)
bash linux/pack-helpers.sh "$work/bundle" "$work/build"
for name in network dot speech; do
  test -x "$work/bundle/Helpers/charm-$name"
done
for file in Network Dot Speech; do
  test -s "$work/bundle/Resources/${file}Notices.txt"
done

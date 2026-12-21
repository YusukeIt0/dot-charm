#!/bin/bash
# Build into a new staging directory. Never install, publish or replace an app.
set -euo pipefail
cd "$(dirname "$0")"
if [[ "$#" == 1 && "$1" == --distribution ]]; then
  : "${CHARM_UPDATE_PUBLIC_KEY:?A distribution requires the public Sparkle verification key}"
elif [[ "$#" != 0 ]]; then
  echo "Usage: mac/build.sh [--distribution]" >&2
  exit 1
fi
stage=$(mktemp -d "${TMPDIR:-/tmp}/charm-build.XXXXXXXX")
app="$stage/Dot charm.app"
contents="$app/Contents"
mkdir -p "$contents"/{MacOS,Resources,Helpers} "$stage/AppIcon.iconset"
cp Info.plist "$contents/"
source sparkle.sh
sparkle "$stage"
configure_feed "$contents/Info.plist"
mkdir "$contents/Frameworks"
ditto "$stage/sparkle/Sparkle.framework" "$contents/Frameworks/Sparkle.framework"
cp "$stage/sparkle/LICENSE" "$contents/Resources/Sparkle-LICENSE"
cp -R Resources/ "$contents/Resources/"
cp ../LICENSE "$contents/Resources/LICENSE"
plutil -lint -s Info.plist Resources/*/Localizable.strings
(
  cd relay
  go build -tags=ts_omit_logtail -mod=readonly -trimpath -buildvcs=false -ldflags="-s -w" -o "$contents/Helpers/charm-network" .
  go build -mod=readonly -trimpath -buildvcs=false -ldflags="-s -w" -o "$contents/Helpers/charm-watch" ./cmd/watch
  go list -tags=ts_omit_logtail -mod=readonly -deps -f '{{if .Module}}{{if not .Module.Main}}{{.Module.Path}} {{.Module.Dir}}{{end}}{{end}}' ./... |
    sort -u | while read -r module dir; do
      [[ -n "$module" ]] || continue
      printf '\n%s\n\n' "$module"
      found=0
      for file in "$dir"/LICENSE* "$dir"/NOTICE*; do
        [[ -f "$file" ]] || continue
        cat "$file"
        found=1
      done
      [[ $found == 1 ]] || { echo "Missing license for $module" >&2; exit 1; }
    done > "$contents/Resources/ThirdPartyNotices.txt"
)
bash pack-dot.sh "$contents" >&2
bash pack-speech.sh "$contents" "$stage" >&2
bash pack-watch.sh "$contents" "$stage" >&2
swift Icon.swift "$stage/AppIcon.iconset"
iconutil -c icns "$stage/AppIcon.iconset" -o "$contents/Resources/AppIcon.icns"
swiftc -parse-as-library -swift-version 5 -target arm64-apple-macosx14.0 -O -warnings-as-errors \
   -F "$contents/Frameworks" -Xlinker -rpath -Xlinker @executable_path/../Frameworks \
   Client/*.swift -o "$contents/MacOS/DotCharm"
printf '%s\n' "$app"

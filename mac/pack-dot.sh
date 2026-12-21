#!/bin/bash
# Package the private tunnel runtime independently of the USB and network tools.
set -euo pipefail
contents="$1"
cd "$(dirname "$0")/dot"
go build -mod=readonly -trimpath -buildvcs=false -ldflags="-s -w" -o "$contents/Helpers/charm-dot" .
go list -mod=readonly -deps -f '{{if .Module}}{{if not .Module.Main}}{{.Module.Path}} {{.Module.Dir}}{{end}}{{end}}' . |
  sort -u | while read -r module dir; do
    [[ -n "$module" ]] || continue
    printf '\n%s\n\n' "$module"
    found=0
    for file in "$dir"/LICENSE* "$dir"/COPYING* "$dir"/NOTICE*; do
      [[ -f "$file" ]] || continue
      cat "$file"
      found=1
    done
    [[ $found == 1 ]] || { echo "Missing license for $module" >&2; exit 1; }
  done > "$contents/Resources/DotNotices.txt"

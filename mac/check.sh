#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
(cd relay && go test -mod=readonly -tags=ts_omit_logtail ./...)
(cd dot && go test -mod=readonly ./...)
work=$(mktemp -d "${TMPDIR:-/tmp}/charm-check.XXXXXXXX")
trap 'rm -f "$work/check"; rmdir "$work"' EXIT
swiftc -parse-as-library -swift-version 5 -target arm64-apple-macosx14.0 -warnings-as-errors \
  -typecheck Client/*.swift
swiftc -parse-as-library -swift-version 5 -target arm64-apple-macosx14.0 -warnings-as-errors \
  Client/Connection.swift Client/AppRemoval.swift Client/Setup.swift Client/DotForm.swift Client/DotSession.swift tests/Check.swift -o "$work/check"
"$work/check" Resources

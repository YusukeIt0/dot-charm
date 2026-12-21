#!/bin/bash
# Source from build.sh and check.sh with a private staging directory.
sparkle() {
  local dest="$1/sparkle" archive="$1/Sparkle.tar.xz"
  mkdir "$dest"
  if [[ -n "${CHARM_DOWNLOADS:-}" && -f "$CHARM_DOWNLOADS/Sparkle.tar.xz" ]]; then
    archive="$CHARM_DOWNLOADS/Sparkle.tar.xz"
  else
    curl -fLsS --retry 2 --max-time 240 \
      https://github.com/sparkle-project/Sparkle/releases/download/2.11.0/Sparkle-2.11.0.tar.xz -o "$archive"
  fi
  echo "34940e60a4f8a0b1c3bcbb8a6ecc15a0708b55d0b667e9a3bfc732df354bb89e  $archive" | shasum -a 256 -c - >&2
  tar -xJf "$archive" -C "$dest" Sparkle.framework bin LICENSE
  codesign --verify --deep --strict "$dest/Sparkle.framework"
}

configure_feed() {
  # Only a public verification key belongs in a build. Local previews have no feed.
  if [[ -n "${CHARM_UPDATE_PUBLIC_KEY:-}" ]]; then
    [[ "$CHARM_UPDATE_PUBLIC_KEY" =~ ^[A-Za-z0-9+/]{43}=$ ]] || { echo "Invalid Sparkle public key" >&2; return 1; }
    plutil -insert SUPublicEDKey -string "$CHARM_UPDATE_PUBLIC_KEY" "$1"
  fi
}

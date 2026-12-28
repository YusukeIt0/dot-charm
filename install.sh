#!/bin/bash
# macOS ships Bash 3.2. Parse the entire installer before doing anything on a pipe.
dotcharm_install() (
  set -euo pipefail
  export PATH=/usr/bin:/bin:/usr/sbin:/sbin
  unset CDPATH
  fail() { printf 'Dot charm: %s\n' "$1" >&2; exit 1; }
  if [[ "$(uname -s)" == Linux ]]; then
    [[ "$(uname -m)" == x86_64 && $EUID != 0 ]] ||
      fail "Use a regular user account on x86-64 Linux."
    [[ -x /usr/bin/python3 ]] || fail "Install Python 3 first."
    work=$(mktemp -d /tmp/dot-charm.XXXXXXXX)
    trap 'rm -rf -- "$work"' EXIT
    curl -qfsS --proto '=https' --retry 2 --connect-timeout 15 --max-time 90 \
      --output "$work/bootstrap.py" \
      'https://raw.githubusercontent.com/YusukeIt0/dot-charm/main/linux/bootstrap.py' </dev/null
    /usr/bin/python3 -I -B "$work/bootstrap.py" </dev/null
    return
  fi
  export LC_ALL=C
  [[ "$(uname -s)" == Darwin && "$(sysctl -n hw.optional.arm64)" == 1 ]] ||
    fail "An Apple silicon Mac is required."
  os=$(sw_vers -productVersion)
  check_os() {
    local version pattern='^[0-9]{1,4}(\.[0-9]{1,4}){0,2}$'
    for version in "$os" "$1"; do
      [[ "$version" =~ $pattern ]] || fail "Cannot verify the macOS version."
    done
    awk -v os="$os" -v minimum="$1" 'BEGIN {
      split(os,a,"[.]"); split(minimum,b,"[.]")
      for (i=1;i<=3;i++) if (a[i]+0 != b[i]+0) exit (a[i]+0 < b[i]+0)
    }' || fail "macOS $1 or later is required."
  }
  check_os 14.0

  name='Dot charm.app'
  apps="$HOME/Applications"
  check_destination() {
    local dest
    for dest in "/Applications/$name" "$apps/$name"; do
      if [[ -e "$dest" || -L "$dest" ]]; then
        fail "Found $dest. Use Settings > Update Mac app. For a preview without that option, quit Dot charm and replace only the app in this folder from the DMG."
      fi
    done
  }
  check_destination
  [[ "$HOME" == /* && ! -L "$apps" ]] || fail "Check your home Applications folder."
  mkdir -p "$apps"
  work=$(mktemp -d "$apps/.dot-charm.XXXXXXXX")
  volume="$work/image"
  cleanup() {
    # Leave a still-mounted image alone if macOS cannot detach it.
    if [[ -d "$volume" ]] && ! rmdir "$volume" 2>/dev/null; then
      hdiutil detach -quiet "$volume" || return 1
    fi
    rm -rf -- "$work"
  }
  trap cleanup EXIT
  cd "$work"
  fetch() {
    curl -qfsSL --proto '=https' --proto-redir '=https' --retry 2 --connect-timeout 15 \
      --output "$1" "$2" </dev/null
  }
  field() { plutil -extract "$1" raw -expect "$2" -o - release.json; }
  echo 'Finding the latest stable Dot charm release…'
  fetch release.json 'https://api.github.com/repos/YusukeIt0/dot-charm/releases/latest' ||
    fail "Cannot fetch the latest release. Check the GitHub Releases page."
  tag=$(field tag_name string)
  [[ "$(field draft bool)" == false && "$(field prerelease bool)" == false &&
     "$tag" =~ ^mac-v[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "Expected a stable Mac release."
  version="${tag#mac-v}"
  image="Dot-charm-$version.dmg"
  url="https://github.com/YusukeIt0/dot-charm/releases/download/$tag/$image"
  count=$(field assets array)
  hash=
  for ((i=0; i<count; i++)); do
    [[ "$(field "assets.$i.name" string)" == "$image" ]] || continue
    [[ -z "$hash" && "$(field "assets.$i.browser_download_url" string)" == "$url" ]] ||
      fail "Unexpected disk image location or duplicate image."
    digest=$(field "assets.$i.digest" string) || fail "Missing disk image checksum."
    [[ "$digest" =~ ^sha256:[0-9a-f]{64}$ ]] || fail "Invalid disk image checksum."
    hash="${digest#sha256:}"
  done
  [[ -n "$hash" ]] || fail "Cannot find $image in this release."

  echo "Downloading Dot charm $version…"
  fetch "$image" "$url"
  printf '%s  %s\n' "$hash" "$image" | shasum -a 256 -c - >/dev/null ||
    fail "The download does not match the release checksum."
  signer='anchor apple generic and certificate leaf[subject.OU] = "27K9A27SGR" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists'
  codesign --verify --strict -R "=$signer" "$image" || fail "Unexpected disk image signature."
  spctl --assess --type open --context context:primary-signature "$image"
  mkdir "$volume"
  hdiutil attach -quiet -readonly -nobrowse -noautoopen -mountpoint "$volume" "$image" </dev/null
  [[ -d "$volume/$name" && ! -L "$volume/$name" ]] || fail "Missing app in disk image."
  ditto "$volume/$name" "$work/$name"
  hdiutil detach -quiet "$volume"
  codesign --verify --deep --strict -R "=$signer" "$name" || fail "Unexpected app signature."
  spctl --assess --type execute "$name"
  info() { plutil -extract "$1" raw -expect string -o - "$name/Contents/Info.plist"; }
  [[ "$(info CFBundleIdentifier)" == app.tripsurf.dotcharm.mac &&
     "$(info CFBundleShortVersionString)" == "$version" ]] || fail "Wrong app or version."
  check_os "$(info LSMinimumSystemVersion)"

  # Stage on the destination volume. A concurrent installer must never be replaced.
  check_destination
  mv -n "$work/$name" "$apps/"
  [[ ! -e "$work/$name" ]] || fail "Another installation appeared. Nothing was replaced."
  echo "Installed Dot charm $version. Opening the app…"
  open "$apps/$name"
)
dotcharm_install

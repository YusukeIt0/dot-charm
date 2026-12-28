#!/bin/bash
# Build only. Sign, notarize and staple the resulting image separately.
# In the build venv: python3 -m pip install ds_store==1.3.4 mac_alias==2.2.4
set -euo pipefail
if [[ $# != 2 || ! -d "$1" || "$2" != /*.dmg || -e "$2" || -L "$2" ]]; then
  echo "Usage: mac/package-dmg.sh <signed-app> <new-absolute-path.dmg>" >&2
  exit 1
fi
app=$(cd -- "$1" && pwd -P)
parent=$(cd -- "$(dirname "$2")" && pwd -P)
if [[ "$app" != *.app || "$parent/" == "$app/"* ]]; then
  echo "Choose an output directory outside the app bundle." >&2
  exit 1
fi
codesign --verify --deep --strict "$app"
python3 -BP -c 'import ds_store, mac_alias, PIL'

work=$(mktemp -d "$parent/.charm-dmg.XXXXXXXX")
volume="$work/Dot charm"
cleanup() {
  # Never recursively remove a volume if detaching failed.
  if [[ -d "$volume" ]] && ! rmdir "$volume" 2>/dev/null; then
    hdiutil detach -quiet "$volume" || return 1
  fi
  rm -rf -- "$work"
}
trap cleanup EXIT
mkdir "$work/files" "$volume"
ditto "$app" "$work/files/Dot charm.app"
ln -s /Applications "$work/files/Applications"
hdiutil create -quiet -fs HFS+ -volname "Dot charm" -format UDRW \
  -srcfolder "$work/files" "$work/writable.dmg"
hdiutil attach -quiet -nobrowse -noautoopen -mountpoint "$volume" "$work/writable.dmg"
codesign --verify --deep --strict "$volume/Dot charm.app"
[[ "$(readlink "$volume/Applications")" == /Applications ]]

# Set the layout on the image itself. No Finder or automation access is needed.
python3 -BP - "$volume" <<'PY'
from pathlib import Path
import sys
from ds_store import DSStore
from mac_alias import Alias
from PIL import Image, ImageDraw

volume = Path(sys.argv[1])
background = volume / ".background.png"
width, height = 600, 272
image = Image.new("RGB", (width * 3, height * 3), "#f4f8ff")
draw = ImageDraw.Draw(image)
# Three dots echo the waiting bubble on the watch.
for x, color in zip((243, 259, 275), ("#bdcff6", "#8cb2fc", "#5394fb")):
    draw.ellipse(((x-4)*3, 112*3, (x+4)*3, 120*3), fill=color)
for points in ([(291, 116), (353, 116)], [(335, 98), (353, 116), (335, 134)]):
    draw.line([(3*x, 3*y) for x, y in points], fill="#2472e9", width=15, joint="curve")
image.resize((width, height), Image.Resampling.LANCZOS).save(background)

alias = Alias.for_file(str(background))
# Keep the temporary build directory out of the published Finder metadata.
alias.volume.posix_path = b"/Volumes/Dot charm"
with DSStore.open(str(volume / ".DS_Store"), "w+") as layout:
    root = layout["."]
    root["vSrn"] = ("long", 1)
    root["icvl"] = ("type", b"icnv")
    root["bwsp"] = dict(WindowBounds="{{140, 160}, {%d, %d}}" % (width, height),
                        ShowStatusBar=False, ShowToolbar=False, ShowSidebar=False,
                        ShowPathbar=False, ShowTabView=False, ContainerShowSidebar=False)
    root["icvp"] = dict(viewOptionsVersion=1, arrangeBy="none", iconSize=112.0,
                        textSize=14.0, labelOnBottom=True, showItemInfo=False,
                        backgroundType=2, backgroundImageAlias=alias.to_bytes())
    layout["Dot charm.app"]["Iloc"] = (137, 116)
    layout["Applications"]["Iloc"] = (463, 116)
PY
hdiutil detach -quiet "$volume"
hdiutil convert -quiet "$work/writable.dmg" -format UDZO -o "$work/package.dmg"
hdiutil verify -quiet "$work/package.dmg"
# Publish locally only if the destination is still unused.
python3 -BP -c 'import os, sys; os.link(sys.argv[1], sys.argv[2])' "$work/package.dmg" "$2"
printf '%s\n' "$2"

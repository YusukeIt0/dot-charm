"""Run the piped installer with local release fixtures and a disposable home."""
from hashlib import sha256
import json
from pathlib import Path
import plistlib
import subprocess
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[2]
API = "https://api.github.com/repos/YusukeIt0/dot-charm/releases/latest"
NAME = "Dot-charm-0.1.2.dmg"
URL = "https://github.com/YusukeIt0/dot-charm/releases/download/mac-v0.1.2/" + NAME
APP = "Dot charm.app"

# PATH is fixed by the installer. Use functions in the same bash process so
# the installer still runs from stdin and uses the real plutil and shasum.
STUBS = r"""
record() { echo "$1" >> "$FIXTURE/events"; }
sysctl() { echo 1; }
sw_vers() { echo 14.0; }
curl() {
    while [[ $# -gt 2 && $1 != --output ]]; do shift; done
    [[ $1 == --output ]] || return 1
    local src
    case "$3" in
        "$API") record release; src=release.json ;;
        "$URL") record download; src=image ;;
        *) record unexpected; return 1 ;;
    esac
    cp "$FIXTURE/$src" "$2"
}
hdiutil() {
    record "$1"
    case "$1" in
        attach)
            while [[ $# -gt 1 && $1 != -mountpoint ]]; do shift; done
            [[ $1 == -mountpoint && $2 == "$HOME/Applications/"* ]] || return 1
            if [[ $CASE == linked-app ]]; then
                ln -s "$FIXTURE/Dot charm.app" "$2/"
            else
                cp -R "$FIXTURE/Dot charm.app" "$2/"
            fi
            ;;
        detach) mv "$3/Dot charm.app" "$FIXTURE/detached.app" ;;
        *) return 1 ;;
    esac
}
codesign() {
    local kind=image
    if [[ ${!#} == "Dot charm.app" ]]; then kind=app; fi
    record "$kind-signature"
    [[ $* == *'-R =anchor apple generic and certificate leaf[subject.OU] = "27K9A27SGR"'* &&
       $* == *'certificate leaf[field.1.2.840.113635.100.6.1.13] exists'* && $CASE != "$kind-signature" ]]
}
spctl() { record "$3-policy"; [[ $CASE != "$3-policy" ]]; }
open() { record open; [[ $1 == "$HOME/Applications/Dot charm.app" && -d $1 ]]; }
"""


STEPS = "release download image-signature open-policy attach detach app-signature execute-policy open".split()


def exercise(root, case, last):
    home, temp = root / "test home", root / "scratch"
    home.mkdir()
    temp.mkdir()
    system = root / "Applications"
    target = home / "Applications" / APP
    fixture = root / APP / "Contents"
    fixture.mkdir(parents=True)
    info = dict(CFBundleIdentifier="app.tripsurf.dotcharm.mac", CFBundleShortVersionString="0.1.2",
                LSMinimumSystemVersion="14.0")
    if case == "wrong-app":
        info["CFBundleIdentifier"] = "example.other"
    elif case == "old-app":
        info["CFBundleShortVersionString"] = "0.1.1"
    elif case == "incompatible":
        info["LSMinimumSystemVersion"] = "14.1"
    (fixture / "Info.plist").write_bytes(plistlib.dumps(info))
    image = b"test disk image"
    asset = dict(name=NAME, browser_download_url=URL, digest="sha256:" + sha256(image).hexdigest())
    release = dict(tag_name="mac-v0.1.2", draft=False, prerelease=False, assets=[{"name": "notes"}, asset])
    if case in ("draft", "prerelease"):
        release[case] = True
    elif case == "tag":
        release["tag_name"] = "watch-updates"
    elif case == "name":
        asset["name"] = "another.dmg"
    elif case == "url":
        asset["browser_download_url"] = URL.replace("github.com", "example.invalid")
    elif case == "duplicate":
        release["assets"].append(asset)
    elif case == "no-digest":
        del asset["digest"]
    elif case == "tampered":
        image += b"!"
    elif case in ("user", "system"):
        existing = target if case == "user" else system / APP
        existing.mkdir(parents=True)
        (existing / "marker").write_text("original")
    (root / "release.json").write_text(json.dumps(release))
    (root / "image").write_bytes(image)
    (root / "events").touch()
    script = (ROOT / "install.sh").read_text()
    # Redirect absolute system app checks without changing $HOME/Applications.
    assert '"/Applications/' in script
    script = script.replace('"/Applications/', '"$FIXTURE/Applications/')
    env = dict(HOME=str(home), TMPDIR=str(temp), FIXTURE=str(root), CASE=case, API=API, URL=URL)
    if case == "truncated":
        script = script[:script.index("  echo \"Downloading")]
    proc = subprocess.run(["/bin/bash", "-s"], input=STUBS + script, text=True, env=env,
                          cwd=root, capture_output=True, timeout=15)
    events = (root / "events").read_text().splitlines()
    assert (proc.returncode == 0) == (case == "ok"), (case, events, proc.stderr)
    expected = STEPS[:STEPS.index(last) + 1] if last else []
    assert events == expected, (case, events, proc.stderr)
    assert not list(temp.iterdir()) and not list(target.parent.glob(".dot-charm.*")), case
    assert target.exists() == (case in ("ok", "user")), case
    if case == "ok":
        assert (target / "Contents/Info.plist").read_bytes() == (fixture / "Info.plist").read_bytes()
    if case in ("user", "system"):
        assert (existing / "marker").read_text() == "original"
        assert str(existing) in proc.stderr and "preview" in proc.stderr


if __name__ == "__main__":
    cases = {"ok": "open", "user": None, "system": None, "truncated": None,
             "tampered": "download", "linked-app": "detach"}
    for case in ("draft", "prerelease", "tag", "name", "url", "duplicate", "no-digest"):
        cases[case] = "release"
    for case in ("image-signature", "open-policy", "app-signature", "execute-policy"):
        cases[case] = case
    for case in ("wrong-app", "old-app", "incompatible"):
        cases[case] = "execute-policy"
    for case, last in cases.items():
        with TemporaryDirectory() as tmp:
            exercise(Path(tmp), case, last)
    print(f"{len(cases)} Mac installer checks passed")

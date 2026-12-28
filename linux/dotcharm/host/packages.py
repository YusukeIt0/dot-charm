"""Distribution packages needed by an already verified Linux bundle."""
import os
import subprocess

from ..protocol import Error


def desktop_session():
    return any(os.environ.get(k) for k in
               ("XDG_CURRENT_DESKTOP", "DESKTOP_SESSION", "WAYLAND_DISPLAY", "DISPLAY"))


def missing(desktop):
    names = ["libharfbuzz0b", "libfreetype6", "libopenblas0-pthread", "fonts-noto-color-emoji"]
    if desktop:
        names.extend(("python3-gi", "gir1.2-gtk-3.0", "gir1.2-ayatanaappindicator3-0.1",
                      "librsvg2-common", "adwaita-icon-theme", "libsecret-tools", "gnome-keyring",
                      "fonts-noto-cjk"))
    else:
        names.append("systemd")
    result = []
    query = r"-f=${Architecture} ${db:Status-Status}\n"
    for name in names:
        info = subprocess.run(["/usr/bin/dpkg-query", "-W", query, name],
                              capture_output=True, timeout=10)
        if info.returncode or not {b"amd64 installed", b"all installed"}.intersection(info.stdout.splitlines()):
            result.append(name)
    return result


def prepare(desktop, interactive):
    needed = missing(desktop)
    if not needed:
        return
    print("Required Linux packages:", *needed, flush=True)
    if not interactive or not os.path.isfile("/usr/bin/sudo"):
        print("Install these packages and run the installer again.")
        raise Error("permission")
    # Never give a package manager the caller's working directory, process
    # environment or piped shell input. Only fixed package names reach apt.
    with open("/dev/tty", "rb") as tty:
        for args in (["update"], ["install", "--no-remove", "--no-install-recommends", *needed]):
            subprocess.run(["/usr/bin/sudo", "--", "/usr/bin/apt-get", *args], check=True,
                           stdin=tty, cwd="/", env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin"})
    if missing(desktop):
        raise Error("permission")

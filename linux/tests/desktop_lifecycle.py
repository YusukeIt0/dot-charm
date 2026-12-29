"""Exercise the launcher before and after quitting from the terminal."""
from pathlib import Path
import os
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from dotcharm.client import Client
from dotcharm.desktop import app
from dotcharm.paths import Layout
from gi.repository import GLib, Gtk


def run():
    layout = Layout.current()
    if (str(layout.home) != os.environ.get("CHARM_TEST_HOME") or
            layout.config != layout.home / "config" or layout.root.exists()):
        raise SystemExit("Run through check-desktop.sh with a fresh test home")
    client = Client(layout)
    launcher = [sys.executable, "-I", "-B", layout.bundle / "run.py"]
    activating = []
    passed = []
    until = time.monotonic() + 20

    def exercise():
        if time.monotonic() > until:
            Gtk.Application.get_default().quit()
            return False
        windows = [w for w in Gtk.Window.list_toplevels() if isinstance(w, Gtk.ApplicationWindow)]
        if len(windows) != 1 or not layout.socket.exists():
            return True
        window, = windows
        if not activating:
            assert not window.get_visible()
            activating.append(subprocess.Popen(launcher + ["_desktop"]))
        elif window.get_visible() and activating[-1].poll() == 0:
            assert window.get_size()[0] >= 466
            if len(activating) == 1:
                window.close()
                return True
            assert client.request("status", launch=False)["stopped"]
            if len(activating) == 2:
                window.close()
                return True
            client.request("quit")
            passed.append(True)
            return False
        elif not window.get_visible() and activating[-1].poll() == 0:
            if len(activating) == 1:
                assert client.request("stop", launch=False)["stopped"]
            else:
                # Reopen before the hidden desktop's next passive poll.
                client.request("quit")
                assert not layout.socket.exists()
            activating.append(subprocess.Popen(launcher + ["_desktop"]))
        return True

    GLib.timeout_add(200, exercise)
    GLib.timeout_add_seconds(25, lambda: Gtk.Application.get_default().quit())
    try:
        assert app.start(client, background=True) == 0
        assert passed and not layout.socket.exists()
        print("Background, activation, close, stop, reopen after CLI quit and passive exit passed")
    finally:
        client.quiesce()


if __name__ == "__main__":
    run()

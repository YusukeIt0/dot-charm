"""Activate one verified bundle. No user data lives in a release directory."""
import json
import os
import re
import shutil
import subprocess
from uuid import uuid4

from ..core.session import BUSY, UPDATING
from ..protocol import Error
from . import packages, server
from .installation import Installation, write_file
from .settings import Settings


def version(bundle):
    raw = (bundle / "Resources/version").read_text()
    if not re.fullmatch(r"[0-9]{1,9}(\.[0-9]{1,9}){2}\n", raw):
        raise Error("settings")
    return tuple(map(int, raw.split(".")))


def launch(bundle, arg):
    return ["/usr/bin/python3", "-I", "-B", str(bundle / "run.py"), arg]


def check(bundle):
    for helper in ("network", "watch", "speech", "speech-avx2", "dot"):
        if not os.access(bundle / "Helpers" / ("charm-" + helper), os.X_OK):
            raise Error("unsupported")
    if not os.access(bundle / "Helpers/esptool", os.X_OK):
        raise Error("unsupported")
    subprocess.run(launch(bundle, "_check"), check=True, timeout=30)


def running(client):
    try:
        status = client.request("status", launch=False)
        if status.get("usb") in BUSY or status.get("watchUpdate") in UPDATING:
            raise Error("busy")
        return True
    except Error as exc:
        if str(exc) != "closed":
            raise
        return False


class Upgrade:
    def __init__(self, layout, client_for):
        self.files = Installation(layout)
        self.layout = layout
        self.client_for = client_for

    def _start(self, bundle):
        client = self.client_for(bundle)
        if server.installed(self.layout):
            # The service manager authorizes and performs the entire restart.
            # Losing sudo access before the handoff leaves the old service up.
            client.server("restart")
        result = client.request("status")
        if result["server"] != (bundle / "server").is_file():
            raise Error("service")

    def _recover(self, desktop):
        files = self.files
        if not files.pending.exists():
            return
        old, new, restart = json.loads(files.pending.read_bytes())
        if ((old is not None and not files.build_name(old)) or not files.build_name(new)
                or old == new or type(restart) is not bool):
            raise Error("settings")
        previous = files.root / old if old else None
        candidate = files.root / new
        current = files.active()
        if current not in (previous, candidate) or (previous and
                (not previous.is_dir() or previous.is_symlink())):
            raise Error("settings")
        if current == candidate:
            if not server.installed(self.layout):
                self.client_for(candidate).quiesce()
            files.select(previous)
        if previous is None:
            files.unlink(desktop)
        elif restart:
            client = self.client_for(previous)
            if not running(client):
                self._start(previous)
            elif server.installed(self.layout) and client.request("status").get("build") == new:
                self._start(previous)
        if candidate.exists():
            shutil.rmtree(candidate)
        files.pending.unlink()

    def install(self, expected, update):
        files, bundle = self.files, self.layout.bundle
        if (self.files.packaged or bundle.parent.parent != files.root or bundle.name != "bundle"
                or (bundle / "Resources/version").read_text() != expected + "\n"):
            raise Error("unsupported")
        with files.lock(exclusive=True):
            fresh = not files.profile.exists()
            prior_mode = desktop = files.mode(create=True)
            self._recover(desktop)
            old = files.active()
            if update and old is None:
                raise Error("closed")
            if old and (version(old) >= version(bundle) or (old / "server").is_file() == desktop):
                raise Error("settings")
            prefs = Settings(self.layout).read("en")
            if not old:
                if fresh and server.installed(self.layout):
                    desktop = False
                choice = os.environ.get("DOT_CHARM_MODE")
                if choice is not None:
                    if choice not in ("desktop", "server"):
                        print("Choose DOT_CHARM_MODE=desktop or DOT_CHARM_MODE=server.")
                        raise Error("unsupported")
                    desktop = choice == "desktop"
                    if not fresh and desktop != prior_mode and (prefs.slot or server.installed(self.layout)):
                        print("Keep the existing mode to preserve saved credentials and the server unit.")
                        raise Error("storage")
                print("Installing Dot charm in", "desktop" if desktop else "server", "mode.", flush=True)
            if desktop and server.installed(self.layout):
                raise Error("service")
            packages.prepare(desktop, interactive=not update)
            files.generate(bundle, desktop)
            check(bundle)
            if fresh or desktop != prior_mode:
                files.bind(desktop)
            try:
                self._activate(old, desktop)
            except BaseException:
                if not files.pending.exists() and not files.active():
                    if fresh:
                        files.profile.unlink(missing_ok=True)
                    elif desktop != prior_mode:
                        files.bind(prior_mode)
                raise
        if not old:
            if desktop:
                print("Installed Dot charm. Open it from the applications menu.")
            elif server.installed(self.layout):
                action = "enable" if (files.root / "resume-at-boot").is_file() else "start"
                print(f"Installed Dot charm. Run ~/.local/bin/dot-charm server {action} to resume.")
            else:
                print("Installed Dot charm. Run ~/.local/bin/dot-charm setup to get started.")
            if desktop and (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
                subprocess.Popen(launch(files.current, "_desktop"), start_new_session=True,
                                 stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL)
        else:
            print("Updated Dot charm to", expected)

    def _activate(self, old, desktop):
        files = self.files
        new = files.root / ("build-" + uuid4().hex)
        restart = bool(old and running(self.client_for(old)))
        journal = [old.name if old else None, new.name, restart]
        write_file(files.pending, json.dumps(journal))
        try:
            self.layout.bundle.rename(new)
            if not old:
                files.link(desktop)
            if restart and not server.installed(self.layout):
                self.client_for(old).quiesce()
            # Re-read after all earlier writes have drained.
            Settings(self.layout).read("en")
            files.select(new)
            if restart:
                self._start(new)
            files.pending.unlink()
        except BaseException:
            self._recover(desktop)
            raise
        # Keep one previous verified bundle. Only collect our own releases.
        for path in files.root.iterdir():
            if path not in (new, old) and files.build_name(path.name) and (path / "dot-charm").is_file():
                shutil.rmtree(path, ignore_errors=True)

    def uninstall(self):
        files = self.files
        with files.lock(exclusive=True):
            files.check()
            if not files.packaged or files.pending.exists():
                raise Error("unsupported")
            desktop = files.mode()
            client = self.client_for(self.layout.bundle)
            if server.installed(self.layout):
                marker = files.root / "resume-at-boot"
                if server.boot_enabled():
                    write_file(marker, "")
                else:
                    marker.unlink(missing_ok=True)
                client.server("disable")
            else:
                client.quiesce()
            if desktop:
                files.save_login()
            # Drop the selector first. If removal is interrupted, rerunning
            # the installer can now restore any missing entry points.
            files.select(None)
            files.unlink(desktop)
            for path in files.root.iterdir():
                if files.build_name(path.name) and (path / "dot-charm").is_file():
                    shutil.rmtree(path)

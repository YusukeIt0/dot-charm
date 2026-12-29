"""One installation per user. The profile survives removal with the data."""
from contextlib import contextmanager
import fcntl
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from uuid import uuid4

from ..paths import private_directory
from ..protocol import Error
from .entries import desktop_entry
from .packages import desktop_session


def write_file(path, contents, mode=0o600):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        pending = Path(stream.name)
        try:
            stream.write(contents.encode())
            stream.flush()
            os.fchmod(stream.fileno(), mode)
            os.fsync(stream.fileno())
            os.replace(pending, path)
        finally:
            pending.unlink(missing_ok=True)


class Installation:
    def __init__(self, layout):
        self.layout = layout
        self.root = layout.home.resolve() / ".local/share/dot-charm"
        self.current = self.root / "current"
        self.profile = self.root / "profile"
        self.pending = self.root / "pending"
        self.packaged = layout.bundle.parent == self.root and self.build_name(layout.bundle.name)

    @staticmethod
    def build_name(value):
        return isinstance(value, str) and bool(re.fullmatch(r"build-[a-f0-9]{32}", value))

    @contextmanager
    def lock(self, *, exclusive):
        private_directory(self.root)
        fd = os.open(self.root, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
        try:
            try:
                mode = fcntl.LOCK_EX if exclusive else fcntl.LOCK_SH
                fcntl.flock(fd, mode | fcntl.LOCK_NB)
            except BlockingIOError:
                raise Error("busy") from None
            yield
        finally:
            os.close(fd)

    def active(self):
        if not os.path.lexists(self.current):
            return None
        name = os.readlink(self.current)
        path = self.root / name
        if not self.build_name(name) or not path.is_dir() or path.is_symlink():
            raise Error("settings")
        return path

    def mode(self, *, create=False):
        if not os.path.lexists(self.profile) and create and not os.path.lexists(self.current):
            return desktop_session()
        config, desktop = json.loads(self.profile.read_bytes())
        if type(desktop) is not bool or config != str(self.layout.config):
            raise Error("settings")
        return desktop

    def bind(self, desktop):
        write_file(self.profile, json.dumps([str(self.layout.config), desktop]))

    def check(self):
        if self.packaged:
            active = self.active()
            if active != self.layout.bundle:
                raise Error("replaced" if active else "closed")
            if self.mode() == (self.layout.bundle / "server").exists():
                raise Error("settings")

    def read_journal(self):
        old, new, restart = json.loads(self.pending.read_bytes())
        if ((old is not None and not self.build_name(old)) or not self.build_name(new)
                or old == new or type(restart) is not bool):
            raise Error("settings")
        return old, new, restart

    def check_update(self):
        """Read release metadata only. Don't hold an installation lock over the network."""
        import bootstrap

        if not self.packaged:
            raise Error("unsupported")
        try:
            self.check()
            current = bootstrap.bundle_version(self.layout.bundle)
            version, _, digest = bootstrap.latest()
            self.check()
            pending = self.pending.exists()
            if pending and self.read_journal()[0] is None:
                # An interrupted first install has no previous build to update.
                raise Error("macFailed")
            if bootstrap.number(version) <= bootstrap.number(bootstrap.INITIAL_PREVIEW):
                return None
            # The selector can already point at the latest build before commit.
            if bootstrap.number(version) > bootstrap.number(current) or (pending and version == current):
                return version, digest
        except (bootstrap.Error, OSError, ValueError, TypeError, RecursionError):
            raise Error("macFailed") from None

    def maintain(self, action, offer=None):
        if not self.packaged or action not in ("update", "uninstall"):
            raise Error("unsupported")
        update = action == "update"
        script = "bootstrap.py" if update else "run.py"
        try:
            self.check()
            command = [sys.executable, "-I", "-B", self.layout.bundle / script,
                       "update" if update else "_uninstall"]
            if update and offer is not None:
                version, digest = offer
                command.extend((version, digest))
            # Ctrl-C reaches the whole foreground process group. Wait for
            # recovery before returning to the CLI.
            with subprocess.Popen(command) as process:
                try:
                    rc = process.wait()
                except KeyboardInterrupt:
                    process.wait()
                    raise
            if rc == 0:
                return "updated" if update else "removed"
            if update and rc == 3:
                return "current"
            if update and offer is not None and rc == 4:
                raise Error("confirm")
        except (OSError, ValueError, TypeError, subprocess.SubprocessError):
            pass
        raise Error("macFailed" if update else "removeFailed")

    def relaunch(self, background):
        command = [sys.executable, "-I", "-B", str(self.current / "run.py"),
                   "_background" if background else "_desktop"]
        os.execv(command[0], command)

    def select(self, target):
        if target is None:
            self.current.unlink(missing_ok=True)
            return
        tmp = self.root / (".link-" + uuid4().hex)
        tmp.symlink_to(target.name)
        try:
            os.replace(tmp, self.current)
        finally:
            tmp.unlink(missing_ok=True)

    def entries(self, desktop):
        home = self.layout.home
        links = {home / ".local/bin/dot-charm": self.current / "dot-charm"}
        if desktop:
            data = home / ".local/share"
            links[data / "applications/dot-charm.desktop"] = self.current / "dot-charm.desktop"
            links[data / "icons/hicolor/scalable/apps/dot-charm.svg"] = self.current / "Resources/dot-charm.svg"
            links[self.login_entry] = self.root / "login.desktop"
        return links

    @property
    def login_entry(self):
        return self.layout.config / "autostart/dot-charm.desktop"

    def save_login(self):
        # Desktop settings tools can remove the link, edit its destination
        # or replace it with a regular entry containing Hidden=true.
        if not os.path.lexists(self.login_entry):
            write_file(self.root / "login-disabled", "")
        else:
            (self.root / "login-disabled").unlink(missing_ok=True)

    def generate(self, bundle, desktop):
        command = 'exec /usr/bin/python3 -I -B "$HOME/.local/share/dot-charm/current/run.py" "$@"'
        write_file(bundle / "dot-charm", "#!/bin/sh\n" + command + "\n", 0o700)
        if desktop:
            write_file(bundle / "dot-charm.desktop", desktop_entry(self.layout.home))
            if not os.path.lexists(self.root / "login.desktop"):
                write_file(self.root / "login.desktop", desktop_entry(self.layout.home, background=True))
        else:
            (bundle / "server").touch(exist_ok=False)

    def link(self, desktop):
        for path, target in self.entries(desktop).items():
            path.parent.mkdir(parents=True, exist_ok=True)
            if path.is_symlink() and path.readlink() == target:
                continue
            if path == self.login_entry:
                if (self.root / "login-disabled").exists():
                    continue
                if not path.is_symlink() and path.is_file():
                    original = desktop_entry(self.layout.home, background=True)
                    cmd = next(line for line in original.splitlines() if line.startswith("Exec="))
                    if cmd in path.read_text().splitlines():
                        continue
            path.symlink_to(target)

    def unlink(self, desktop):
        for path, target in self.entries(desktop).items():
            if path.is_symlink() and path.readlink() == target:
                path.unlink()

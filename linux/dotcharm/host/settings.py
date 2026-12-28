"""Validate the entire schema before replacing an existing file."""
from dataclasses import asdict, fields
import json
import os
from stat import S_ISREG
import tempfile

from ..core.session import Preferences
from ..protocol import Error


def _unique(items):
    if len(dict(items)) != len(items):
        raise Error("settings")
    return dict(items)


class Settings:
    def __init__(self, layout):
        self.path = layout.root / "session.json"

    def read(self, language):
        try:
            try:
                info = self.path.lstat()
            except FileNotFoundError:
                return Preferences(language)
            if (not S_ISREG(info.st_mode) or info.st_uid != os.getuid()
                    or info.st_mode & 0o077 or info.st_size > 4096):
                raise Error("settings")
            with open(self.path, "rb", opener=lambda p, f: os.open(p, f | os.O_NOFOLLOW)) as stream:
                data = json.load(stream, object_pairs_hook=_unique)
            if not isinstance(data, dict) or data.keys() != {f.name for f in fields(Preferences)}:
                raise Error("settings")
            return Preferences(**data)
        except (OSError, ValueError, TypeError, RecursionError):
            raise Error("settings") from None

    def write(self, prefs):
        try:
            with tempfile.NamedTemporaryFile(dir=self.path.parent, delete=False) as tmp:
                name = tmp.name
                try:
                    tmp.write(json.dumps(asdict(prefs)).encode())
                    tmp.flush()
                    os.fsync(tmp.fileno())
                    os.replace(name, self.path)
                finally:
                    if os.path.lexists(name):
                        os.unlink(name)
            fd = os.open(self.path.parent, os.O_RDONLY | os.O_DIRECTORY)
            try:
                os.fsync(fd)
            finally:
                os.close(fd)
        except OSError:
            raise Error("settings") from None

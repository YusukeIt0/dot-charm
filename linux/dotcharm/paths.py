"""One private configuration root shared by the existing Go helpers."""
from dataclasses import dataclass
import os
from pathlib import Path
from stat import S_ISDIR


def private_directory(path):
    path.mkdir(mode=0o700, parents=True, exist_ok=True)
    info = path.lstat()
    if not S_ISDIR(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise PermissionError("Expected an owner-only Dot charm directory")
    return path


@dataclass(frozen=True)
class Layout:
    bundle: Path
    home: Path
    config: Path

    @classmethod
    def current(cls):
        home = Path(os.environ.get("HOME", ""))
        config = Path(os.environ.get("XDG_CONFIG_HOME") or home / ".config")
        if not home.is_absolute() or not config.is_absolute():
            raise ValueError("Home and configuration directories must be absolute")
        return cls(Path(__file__).resolve().parents[1], home, config)

    @property
    def root(self):
        return self.config / "Dot charm"

    @property
    def socket(self):
        return self.root / "control.sock"

    @property
    def resources(self):
        return self.bundle / "Resources"

    def prepare(self):
        # sockaddr_un.sun_path is 108 bytes including the trailing NUL on Linux.
        for path in (self.socket, self.root / "Network" / "pet.sock"):
            if len(os.fsencode(path)) >= 108:
                raise ValueError("Choose a shorter XDG_CONFIG_HOME for Dot charm")
        private_directory(self.root)

    def helper(self, name):
        if name not in ("network", "dot", "watch"):
            raise ValueError("Unknown companion helper")
        return self.bundle / "Helpers" / ("charm-" + name)

    def helper_env(self):
        # Never inherit shell credentials, alternate control planes or proxies.
        return {"HOME": str(self.home), "XDG_CONFIG_HOME": str(self.config),
                "PATH": "/usr/bin:/bin"}

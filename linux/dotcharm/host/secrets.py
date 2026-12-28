"""Store the tunnel ID and API key together. Only a random slot goes in preferences."""
import json
import os
from pathlib import Path
import re
import stat
import subprocess
from uuid import uuid4

from ..protocol import Error, validate


def _slot(value):
    if not isinstance(value, str) or not re.fullmatch("[0-9a-f]{32}", value):
        raise Error("storage")
    return value


class Desktop:
    def __init__(self, layout):
        self.layout = layout

    def _tool(self, command, slot, data=b""):
        args = ["/usr/bin/secret-tool", command]
        if command == "store":
            args.append("--label=Dot charm")
        args.extend(["application", "dot-charm", "slot", _slot(slot)])
        try:
            return subprocess.run(args, input=data, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                  check=True, timeout=20).stdout
        except (OSError, subprocess.SubprocessError):
            raise Error("storage") from None

    def load(self, slot):
        try:
            return validate(json.loads(self._tool("lookup", slot)))
        except (Error, ValueError, RecursionError):
            raise Error("storage") from None

    def save(self, pair):
        slot = uuid4().hex
        self._tool("store", slot, json.dumps(validate(pair)).encode())
        try:
            if self.load(slot) != pair:
                raise Error("storage")
        except Error:
            self.remove(slot)
            raise
        return slot

    def remove(self, slot):
        self._tool("clear", slot)


def credential_name(uid):
    return f"dot-charm-{uid}"


def server_credential():
    """systemd exposes a read-only runtime file only after credential enrollment."""
    directory = os.environ.get("CREDENTIALS_DIRECTORY")
    if directory is None:
        return None
    if not os.path.isabs(directory):
        raise Error("storage")
    try:
        path = Path(directory) / credential_name(os.getuid())
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        with os.fdopen(fd, "rb") as file:
            info = os.fstat(fd)
            if not stat.S_ISREG(info.st_mode) or info.st_size > 2048 or info.st_mode & 0o007:
                raise Error("storage")
            value = json.loads(file.read(2049))
        if not isinstance(value, dict) or value.keys() != {"slot", "pair"}:
            raise Error("storage")
        return _slot(value["slot"]), validate(value["pair"])
    except (Error, OSError, ValueError, RecursionError):
        raise Error("storage") from None

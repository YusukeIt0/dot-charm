"""Freedesktop launcher and login entries. No writes during app startup."""
from pathlib import Path

from ..protocol import Error


def _argument(path):
    value = str(path)
    if not path.is_absolute() or not value.isprintable():
        raise Error("settings")
    # Two escaping layers: Desktop Entry string, then Exec argument.
    escaped = "".join("\\" + c if c in '"`$\\' else c for c in value)
    return '"' + escaped.replace("\\", "\\\\").replace("%", "%%") + '"'


def desktop_entry(home: Path, *, background=False):
    root = home / ".local/share/dot-charm/current"
    run = _argument(root / "run.py")
    mode = "_background" if background else "_desktop"
    return (
        "[Desktop Entry]\nType=Application\nName=Dot charm\n"
        f"Exec=/usr/bin/python3 -I -B {run} {mode}\n"
        "Icon=dot-charm\nTerminal=false\nCategories=Utility;\n"
        "StartupNotify=false\n"
    )

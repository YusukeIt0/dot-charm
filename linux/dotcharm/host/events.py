"""Accept only the status vocabulary emitted by charm-network and charm-dot."""
import json
import re

from ..core.session import UPDATING

_DOT = {"setup", "waiting", "confirmed", "enableVoice", "keyRejected", "fetchPet",
        "petWaiting", "petDone", "petSame", "petFailed"}
_FIELDS = {
    "state": {"checking", "signin", "approval", "signature", "permission", "admin",
              "offline", "retry", "unknown", "unavailable", "preparing", "modelError", "ready"},
    "watch": {"unknown", "recent", "silent"},
    "watchUpdate": UPDATING | {"watchUpdated", "watchUnconfirmed", "watchOffline",
                               "watchBusy", "watchCharge", "watchFailed", "watchCurrent"},
    "pet": {"waiting", "delivered"},
}
_CONSOLE = "https://console.tailscale.com/admin/machines"
_LOGIN = re.compile(r"https://login\.tailscale\.com/[A-Za-z0-9/._~?&=%:+,@!$()*'#;-]*")


def _unique(items):
    data = dict(items)
    if len(data) != len(items):
        raise ValueError
    return data


def parse(name, line):
    if not line.endswith(b"\n"):
        raise ValueError
    text = line[:-1].decode()
    if name == "dot":
        if text not in _DOT:
            raise ValueError
        return text

    data = json.loads(text, object_pairs_hook=_unique)
    if not isinstance(data, dict) or "state" not in data:
        raise ValueError
    if data.keys() - _FIELDS.keys() - {"offer", "percent", "link"}:
        raise ValueError
    for key, options in _FIELDS.items():
        if key in data and (not isinstance(data[key], str) or data[key] not in options):
            raise ValueError
    for key, low, high in (("offer", 1, 2**32 - 1), ("percent", 0, 100)):
        if key in data and (type(data[key]) is not int or not low <= data[key] <= high):
            raise ValueError

    state = data["state"]
    if state in ("signin", "permission"):
        link = data.get("link")
        if not isinstance(link, str) or not _LOGIN.fullmatch(link):
            raise ValueError
    elif state in ("approval", "signature"):
        if data.get("link", _CONSOLE) != _CONSOLE:
            raise ValueError
        data["link"] = _CONSOLE
    elif "link" in data:
        raise ValueError
    return data

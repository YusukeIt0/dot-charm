"""Shared local control protocol, independent of the service and views."""
import os
import re
import socket
import struct

LANGUAGES = ("ja", "en", "ko", "zh-Hant", "zh-Hans", "fr", "de", "it", "es")
LIMIT = 8192


class Error(Exception):
    """Only fixed codes may cross the control socket."""


def check_peer(conn):
    # Linux SO_PEERCRED reports the UID at connection time.
    if hasattr(socket, "SO_PEERCRED"):
        credentials = conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize("iII"))
        if struct.unpack("iII", credentials)[1] != os.getuid():
            raise Error("permission")


def valid_id(value):
    return isinstance(value, str) and re.fullmatch(r"tunnel_[A-Za-z0-9_-]{16,128}", value) is not None


def valid_key(value):
    return (isinstance(value, str) and not value.startswith("sk-admin-") and
            re.fullmatch(r"sk-[A-Za-z0-9_-]{20,1000}", value) is not None)


def validate(pair):
    if not (isinstance(pair, dict) and pair.keys() == {"tunnelID", "apiKey"}
            and valid_id(pair["tunnelID"]) and valid_key(pair["apiKey"])):
        raise Error("credentials")
    return pair

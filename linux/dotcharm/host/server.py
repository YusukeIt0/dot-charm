"""CLI-only administration. PID 1 loads credentials, the companion runs as its owner."""
import fcntl
import json
import os
from pathlib import Path
import socket
import subprocess
import time
from uuid import uuid4

from ..protocol import Error, check_peer, validate
from .secrets import credential_name
from .settings import Settings

_UNITS = Path("/etc/systemd/system")
_STORE = Path("/etc/credstore.encrypted")


def installed(layout):
    return os.path.lexists(_UNITS / (credential_name(os.getuid()) + ".service"))


def boot_enabled():
    # Reading the boot state needs no administrator privileges.
    unit = credential_name(os.getuid()) + ".service"
    status = subprocess.run(["/usr/bin/systemctl", "is-enabled", unit],
                            capture_output=True, timeout=15)
    if status.stdout.strip() not in (b"enabled", b"disabled"):
        raise Error("service")
    return status.stdout.strip() == b"enabled"


def recovery_status(layout):
    """Allow an explicit re-enrollment when systemd cannot start the service."""
    if not (layout.bundle / "server").is_file():
        raise Error("service")
    try:
        prefs = Settings(layout).read("en")
    except Error:
        raise Error("service") from None
    if not prefs.paired:
        raise Error("service")
    return dict(server=True, saved=bool(prefs.slot), paired=True, language=prefs.language)


def _unit(layout, uid, credential):
    # %h and %u refer to root in a system unit, even when User= is specified.
    if type(uid) is not int or uid <= 0:
        raise Error("permission")
    for path in (layout.home, layout.config):
        if not path.is_absolute() or not str(path).isprintable() or any(c in str(path) for c in '%$"\\'):
            raise Error("service")
    name = credential_name(uid)
    load = f"LoadCredentialEncrypted={name}:{_STORE / name}\n" if credential else ""
    return f"""[Unit]
Description=Dot charm
RequiresMountsFor="{layout.home}" "{layout.config}"

[Service]
Type=exec
User={uid}
UMask=0077
NoNewPrivileges=yes
StandardOutput=null
StandardError=null
Environment="HOME={layout.home}" "XDG_CONFIG_HOME={layout.config}"
{load}ExecStart=/usr/bin/python3 -I -B "{layout.home}/.local/share/dot-charm/current/run.py" _service
Restart=on-failure
RestartSec=5

[Install]
WantedBy=multi-user.target
"""


def _admin(*command, data=b"", allowed=(0,)):
    # Prompt only when explicitly validating sudo. Never run a shell, Python,
    # a file from the bundle or a program resolved through the caller's PATH.
    args = ["/usr/bin/sudo", "-v"] if not command else [
        "/usr/bin/sudo", "-n", "--", "/usr/bin/" + command[0], *command[1:]]
    try:
        result = subprocess.run(args, input=data if command else None, timeout=90,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL if command else None,
                                env={"PATH": "/usr/bin:/bin"})
    except (OSError, subprocess.SubprocessError):
        raise Error("service" if command else "permission") from None
    if result.returncode not in allowed:
        raise Error("service" if command else "permission")
    return result.returncode == 0


def _write(unit, contents):
    pending = unit.with_suffix(".new")
    try:
        _admin("install", "-m", "0644", "/dev/stdin", pending, data=contents.encode())
        _admin("mv", "-T", pending, unit)
    except (Error, KeyboardInterrupt):
        _admin("rm", "-f", pending)
        raise
    _admin("systemctl", "daemon-reload")


def _verify(path, name):
    # Check authentication and the embedded name. _admin discards all output.
    try:
        _admin("systemd-creds", "decrypt", "--name=" + name, path, "-")
    except Error:
        raise Error("storage") from None


def _reconcile(target, backup, replacing):
    # Only a successful negative test establishes absence in the root-owned store.
    missing = _admin("test", "!", "-e", target, allowed=(0, 1))
    if missing and _admin("test", "!", "-e", backup, allowed=(0, 1)):
        return False
    if not replacing:
        raise Error("confirm")
    if missing:
        _verify(backup, target.name)
        _admin("ln", "-T", backup, target)
    # A restored host may no longer have its original decryption key.
    # A confirmed save keeps the previous ciphertext until the new unit
    # has started. Never discard an independent, possibly usable backup.
    if not _admin("test", "!", "-e", backup, allowed=(0, 1)):
        if not _admin("test", backup, "-ef", target, allowed=(0, 1)):
            _verify(target, target.name)
        _admin("rm", "-f", backup)
    return True


def _install_key(target, backup, pending, has_key, slot, pair):
    _admin("mkdir", "-p", "-m", "0700", _STORE)
    payload = json.dumps(dict(slot=slot, pair=pair)).encode()
    _admin("systemd-creds", "encrypt", "--with-key=host", "--name=" + target.name, "-", pending, data=payload)
    _admin("chmod", "0600", pending)
    _verify(pending, target.name)
    if has_key:
        _admin("ln", "-T", target, backup)
        _admin("mv", "-T", pending, target)
    else:
        # A restored home can retain the slot but lack its system key.
        _admin("ln", "-T", pending, target)


def _rollback_key(target, backup, pending, has_key):
    # The failing command may have completed before it was interrupted.
    if has_key:
        if _admin("test", "!", "-e", backup, allowed=(0, 1)):
            return
        if _admin("test", backup, "-ef", target, allowed=(0, 1)):
            _admin("rm", "-f", backup)
        else:
            _admin("mv", "-T", backup, target)
    elif _admin("test", pending, "-ef", target, allowed=(0, 1)):
        _admin("rm", "-f", target)


def _ready(layout, name):
    # Type=exec alone does not establish that the new slot was read.
    for _ in range(50):
        try:
            with socket.socket(socket.AF_UNIX) as peer:
                peer.settimeout(0.2)
                peer.connect(str(layout.socket))
                check_peer(peer)
            _admin("systemctl", "is-active", "--quiet", name)
            return
        except OSError:
            time.sleep(0.1)
    raise Error("service")


def manage(layout, action, pair=None, replacing=False, *, quiesce):
    if not (layout.bundle / "server").is_file() or action not in ("enable", "disable", "start", "stop", "save", "restart"):
        raise Error("unsupported")
    if action == "save":
        validate(pair)
    try:
        layout.prepare()
        fd = os.open(layout.root / "server.lock", os.O_WRONLY | os.O_CREAT | os.O_NOFOLLOW | os.O_NONBLOCK, 0o600)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            _manage(layout, action, pair, replacing, quiesce)
        finally:
            os.close(fd)
    except BlockingIOError:
        raise Error("busy") from None
    except (OSError, ValueError):
        raise Error("service") from None


def _manage(layout, action, pair, replacing, quiesce):
    uid = os.getuid()
    name = credential_name(uid)
    unit = _UNITS / (name + ".service")
    plain, enrolled = _unit(layout, uid, False), _unit(layout, uid, True)
    if installed(layout) and (unit.is_symlink() or not unit.is_file()):
        raise Error("service")
    old = unit.read_text() if unit.is_file() else None
    if old not in (None, plain, enrolled) or (old is None and action not in ("save", "enable")):
        raise Error("service")
    saving = action == "save"
    # A first save can leave a system credential before the slot is recorded.
    # _reconcile checks for that case and requires explicit replacement too.
    if saving and (type(replacing) is not bool or
                   (not replacing and (Settings(layout).read("en").slot or old == enrolled))):
        raise Error("confirm")
    _admin()
    service = unit.name
    if action in ("stop", "disable"):
        quiesce()
        _admin("systemctl", "stop", service)
        if action == "disable":
            _admin("systemctl", "disable", service)
        return
    if action in ("start", "restart"):
        _admin("systemctl", action, service)
        _ready(layout, service)
        return
    new = enrolled if saving else old or plain
    _activate(layout, unit, old, new, pair if saving else None, replacing, quiesce)


def _activate(layout, unit, old, new, pair, replacing, quiesce):
    saving = pair is not None
    service = unit.name
    enabled = old and _admin("systemctl", "is-enabled", "--quiet", service, allowed=(0, 1))
    active = old and _admin("systemctl", "is-active", "--quiet", service, allowed=(0, 3))
    target = _STORE / unit.stem
    pending, backup = target.with_suffix(".new"), target.with_suffix(".previous")
    has_key = saving and _reconcile(target, backup, replacing)
    if not old or saving:
        quiesce()
    writing = starting = False
    try:
        if saving:
            settings = Settings(layout)
            previous = settings.read("en")
            slot = uuid4().hex
            _install_key(target, backup, pending, has_key, slot, pair)
        if old != new:
            writing = True
            _write(unit, new)
        starting = True
        # The boot preference is independent of the current session. Enable
        # a new unit or honor an explicit enable, never change it on key edits.
        if old is None or not saving:
            _admin("systemctl", "enable", service)
        _admin("systemctl", "restart" if saving else "start", service)
        _ready(layout, service)
        if saving and settings.read("en").slot != slot:
            raise Error("storage")
    except (Error, KeyboardInterrupt):
        if saving:
            _rollback_key(target, backup, pending, has_key)
        if starting and (saving or not active):
            _admin("systemctl", "stop", service, allowed=(0, 5))
        if starting and not enabled:
            _admin("systemctl", "disable", service, allowed=(0, 1))
        if writing:
            if old is None:
                _admin("rm", "-f", unit)
                _admin("systemctl", "daemon-reload")
            else:
                _write(unit, old)
        # Enrollment changes the slot and its resume consent together.
        if saving and starting and settings.read(previous.language) == previous.new_key(slot):
            settings.write(previous)
        if active and saving:
            _admin("systemctl", "start", service)
        raise
    else:
        if has_key:
            _admin("rm", "-f", backup)
    finally:
        if saving:
            _admin("rm", "-f", pending)

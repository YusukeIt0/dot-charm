"""Synchronous UI client. Never retry an action after sending it."""
from contextlib import nullcontext
import fcntl
import json
import os
import socket
import sys
import threading
import time
from uuid import uuid4

from .protocol import Error, LIMIT, check_peer


class Client:
    def __init__(self, layout, manager=None, installation=None):
        self.layout = layout
        self.manager = manager
        self.installation = installation
        self._view = uuid4().hex

    def can_manage(self):
        return bool(self.installation and self.installation.packaged)

    def _guard(self):
        if not self.can_manage():
            return nullcontext()
        return self.installation.lock(exclusive=False)

    def check_update(self):
        if not self.can_manage():
            raise Error("unsupported")
        return self.installation.check_update()

    def maintain(self, action, offer=None):
        if not self.can_manage():
            raise Error("unsupported")
        return self.installation.maintain(action, offer)

    def relaunch(self, background):
        self.installation.relaunch(background)

    def server(self, action, pair=None, replacing=False):
        if not self.manager or not (self.layout.bundle / "server").is_file():
            raise Error("unsupported")
        with self._guard():
            if self.can_manage():
                self.installation.check()
            self.manager.manage(self.layout, action, pair, replacing, quiesce=self.quiesce)

    def server_recovery(self):
        if not self.manager:
            raise Error("service")
        return self.manager.recovery_status(self.layout)

    def _start(self):
        if self.manager and self.manager.installed(self.layout):
            raise Error("service")
        command = [sys.executable, "-I", "-B", str(self.layout.bundle / "run.py"), "_service"]
        env = self.layout.helper_env()
        for key in ("LANG", "LANGUAGE", "LC_ALL", "LC_MESSAGES", "XDG_RUNTIME_DIR",
                    "DBUS_SESSION_BUS_ADDRESS", "DISPLAY", "WAYLAND_DISPLAY"):
            if key in os.environ:
                env[key] = os.environ[key]
        actions = [(os.POSIX_SPAWN_OPEN, fd, os.devnull, os.O_RDWR, 0) for fd in range(3)]
        pid = os.posix_spawn(command[0], command, env, file_actions=actions, setsid=True)
        threading.Thread(target=os.waitpid, args=(pid, 0), daemon=True).start()

    def _connect(self, start):
        self.layout.prepare()
        deadline = time.monotonic() + 5
        launched = False
        while True:
            conn = socket.socket(socket.AF_UNIX)
            conn.settimeout(120)
            try:
                conn.connect(str(self.layout.socket))
                check_peer(conn)
                return conn
            except (FileNotFoundError, ConnectionRefusedError):
                conn.close()
                if not start:
                    return None
                if not launched:
                    self._start()
                    launched = True
                if time.monotonic() >= deadline:
                    raise Error("service")
                time.sleep(0.05)
            except Exception:
                conn.close()
                raise

    def request(self, op, *, launch=True, **params):
        try:
            with self._guard():
                if self.can_manage():
                    self.installation.check()
                return self._request(op, launch, params)
        except (OSError, ValueError, TypeError):
            raise Error("service") from None

    def _request(self, op, launch, params):
        try:
            params["view"] = self._view
            data = json.dumps(dict(params, op=op)).encode() + b"\n"
            if len(data) > LIMIT:
                raise Error("unsupported")
            conn = self._connect(launch and op != "quit")
            if conn is None:
                if op != "quit":
                    raise Error("closed")
                self._wait_released()
                return {}
            with conn, conn.makefile("rb") as reader:
                conn.sendall(data)
                line = reader.readline(LIMIT + 1)
                if not line.endswith(b"\n") or len(line) > LIMIT:
                    raise Error("service")
                reply = json.loads(line)
            if "error" in reply:
                raise Error(reply["error"])
            if op == "quit":
                self._wait_released()
            return reply["status"]
        except (OSError, KeyError, ValueError, TypeError, RecursionError):
            raise Error("service") from None

    def quiesce(self):
        """Wait for child shutdown and socket cleanup before swapping binaries."""
        self.request("quit")

    def _wait_released(self):
        fd = os.open(self.layout.root, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
        try:
            for _ in range(200):
                try:
                    fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    return
                except BlockingIOError:
                    time.sleep(0.05)
            raise Error("busy")
        finally:
            os.close(fd)

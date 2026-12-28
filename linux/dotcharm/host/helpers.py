"""Private helper processes. The service serializes commands and callbacks."""
import asyncio
from dataclasses import dataclass
import json
import os
import re

from ..protocol import Error, LIMIT, validate
from .events import parse

_START = {"network": 45, "dot": 65}
_EXIT = 4


@dataclass
class _Run:
    generation: int
    process: asyncio.subprocess.Process
    task: asyncio.Task = None
    closing: asyncio.Task = None
    delivering: bool = False
    failed: bool = False


async def _write(process, frame):
    try:
        process.stdin.write(frame + b"\n")
        await asyncio.wait_for(process.stdin.drain(), 3)
    except (OSError, asyncio.TimeoutError):
        raise Error("service") from None


async def _finish(process):
    # A helper filling stdout during shutdown must not block its own exit.
    while await process.stdout.read(LIMIT):
        pass
    await process.wait()


async def _close(process, reader):
    if reader is not None:
        reader.cancel()
        await asyncio.gather(reader, return_exceptions=True)
    try:
        await asyncio.wait_for(_finish(process), _EXIT)
    except asyncio.TimeoutError:
        if process.returncode is None:
            try:
                process.kill()
            except ProcessLookupError:
                pass
        try:
            await asyncio.wait_for(_finish(process), _EXIT)
        except asyncio.TimeoutError:
            raise Error("service") from None


class Helpers:
    def __init__(self, layout, receive):
        self._layout = layout
        self._receive = receive
        self._runs = {}
        self._serial = 0

    def current(self, name, generation):
        run = self._runs.get(name)
        return run is not None and run.closing is None and run.generation == generation

    def running(self, name):
        run = self._runs.get(name)
        return run is not None and run.closing is None and not run.failed and run.process.returncode is None

    async def start_network(self):
        await self._start("network", {"TS_NO_LOGS_NO_SUPPORT": "true"})

    async def start_dot(self, pair, pending, unknown):
        frame = json.dumps(validate(pair), separators=(",", ":")).encode()
        await self._start("dot", {"CHARM_RESULT_PENDING": pending,
                                  "CHARM_RESULT_UNKNOWN": unknown}, frame)

    async def _start(self, name, extra, frame=None):
        await self.stop(name)
        path = self._layout.helper(name)
        # A missing executable can also produce a child with exit code 127.
        if not path.is_file() or not os.access(path, os.X_OK):
            raise Error("service")
        try:
            process = await asyncio.create_subprocess_exec(
                path, env=self._layout.helper_env() | extra,
                stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
                stderr=asyncio.subprocess.DEVNULL, limit=16 if name == "dot" else LIMIT)
        except (OSError, ValueError):
            raise Error("service") from None
        self._serial += 1
        run = self._runs[name] = _Run(self._serial, process)
        try:
            if frame is not None:
                await _write(process, frame)
            run.task = asyncio.create_task(self._monitor(name, run))
        except (Error, asyncio.CancelledError):
            await self.stop(name)
            raise

    async def send(self, name, line):
        if not self.running(name) or not isinstance(line, str):
            raise Error("service")
        if name == "network" and line != "refresh":
            match = re.fullmatch(r"install-watch ([1-9][0-9]{0,9})", line)
            if not match or int(match[1]) >= 2**32:
                raise Error("service")
        elif name == "dot" and line != "refresh-pet":
            raise Error("service")
        await _write(self._runs[name].process, line.encode())

    async def _monitor(self, name, run):
        clock = asyncio.get_running_loop().time
        deadline = clock() + _START[name]
        try:
            while self.current(name, run.generation):
                try:
                    remaining = None if deadline is None else deadline - clock()
                    line = await asyncio.wait_for(run.process.stdout.readline(), remaining)
                    event = parse(name, line)
                except (ValueError, RecursionError, OSError, asyncio.TimeoutError):
                    event, run.failed = None, True
                if not self.current(name, run.generation):
                    return
                if name == "network" and event and event["state"] == "checking":
                    # Repeated checking events cannot extend the startup deadline.
                    if deadline is None:
                        deadline = clock() + _START[name]
                elif name == "network" or event in ("setup", "waiting", "confirmed", "enableVoice"):
                    deadline = None
                run.delivering = True
                await self._receive(name, run.generation, event)
                run.delivering = False
                if event is None or event == "keyRejected":
                    return
        finally:
            if self.current(name, run.generation):
                await self.stop(name)

    async def stop(self, name):
        run = self._runs.get(name)
        if run is None:
            return
        if run.closing is None:
            run.process.stdin.close()
            # A callback may be stopping itself or waiting on the service lock.
            # Invalidate it immediately and only join a pending pipe read.
            reader = None if run.delivering or run.task is asyncio.current_task() else run.task
            run.closing = asyncio.create_task(_close(run.process, reader))
        # Restarts must also wait for an automatic shutdown to release its socket.
        await asyncio.shield(run.closing)
        if self._runs.get(name) is run:
            del self._runs[name]

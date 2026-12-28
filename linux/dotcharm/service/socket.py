"""One private local endpoint, one bounded request per connection."""
import asyncio
import fcntl
import json
import os
import signal
import stat

from ..protocol import Error, LIMIT, check_peer
from .session import Session


async def serve(layout):
    fd = os.open(layout.root, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        try:
            if not stat.S_ISSOCK(layout.socket.lstat().st_mode):
                raise Error("service")
            layout.socket.unlink()
        except FileNotFoundError:
            pass
        await _run(layout)
    finally:
        os.close(fd)


async def _run(layout):
    session = Session(layout)
    done = asyncio.Event()
    loop = asyncio.get_running_loop()
    for sig in (signal.SIGINT, signal.SIGTERM):
        loop.add_signal_handler(sig, done.set)

    async def accept(reader, writer):
        try:
            check_peer(writer.get_extra_info("socket"))
            line = await asyncio.wait_for(reader.readuntil(b"\n"), 3)
            request = json.loads(line)
            if not isinstance(request, dict) or not isinstance(request.get("op"), str):
                raise Error("unsupported")
            result = {"status": await session.request(**request)}
        except Error as exc:
            result = {"error": str(exc)}
        except Exception:
            result = {"error": "service"}
        try:
            writer.write(json.dumps(result).encode() + b"\n")
            await asyncio.wait_for(writer.drain(), 2)
        except (OSError, TimeoutError):
            pass
        finally:
            writer.close()
            if session.quitting:
                done.set()

    # Delay serving requests until any saved session has begun.
    server = await asyncio.start_unix_server(accept, layout.socket, limit=LIMIT,
                                             start_serving=False)
    try:
        layout.socket.chmod(0o600)
        async with server:
            await session.start()
            await server.start_serving()
            await done.wait()
    finally:
        await session.close()
        layout.socket.unlink(missing_ok=True)

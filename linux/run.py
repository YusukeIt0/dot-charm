"""Isolated Linux launcher. Run with /usr/bin/python3 -I -B."""
import os
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from dotcharm.client import Client
from dotcharm.host import server
from dotcharm.host.settings import Settings
from dotcharm.paths import Layout
from dotcharm.protocol import Error


def run(args):
    if sys.platform != "linux" or os.getuid() == 0:
        raise Error("permission")
    os.umask(0o077)
    layout = Layout.current()
    layout.prepare()
    if args == ["_check"]:
        Settings(layout).read("en")
        return 0
    if args == ["_service"]:
        import asyncio
        from dotcharm.service.socket import serve
        asyncio.run(serve(layout))
        return 0
    client = Client(layout, server)
    if args == ["_quiesce"]:
        client.quiesce()
        return 0
    if args in (["_desktop"], ["_background"]):
        from dotcharm.desktop.app import start
        return start(client, background=args == ["_background"])
    from dotcharm.cli import main
    return main(client, args)


if __name__ == "__main__":
    try:
        sys.exit(run(sys.argv[1:]))
    except Error as exc:
        print("Dot charm —", exc, file=sys.stderr)
        sys.exit(1)
    except (OSError, ValueError, ImportError):
        print("Could not start Dot charm.", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)

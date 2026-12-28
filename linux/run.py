"""Isolated Linux launcher. Run with /usr/bin/python3 -I -B."""
from dataclasses import replace
import os
import signal
import subprocess
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from dotcharm.client import Client
from dotcharm.host import server
from dotcharm.host.installation import Installation
from dotcharm.host.settings import Settings
from dotcharm.paths import Layout
from dotcharm.protocol import Error, LANGUAGES


def run(args):
    if sys.platform != "linux" or os.getuid() == 0:
        raise Error("permission")
    os.umask(0o077)
    if args[:1] in (["_install"], ["_uninstall"], ["update"], ["uninstall"]):
        signal.signal(signal.SIGHUP, signal.SIG_IGN)
    layout = Layout.current()
    layout.prepare()
    installation = Installation(layout)
    if args == ["_uninstall"] or args[:1] == ["_install"]:
        from dotcharm.host.upgrade import Upgrade

        def interrupt(*_):
            raise KeyboardInterrupt

        signal.signal(signal.SIGTERM, interrupt)
        upgrade = Upgrade(layout, lambda path: Client(replace(layout, bundle=path), server))
        if args == ["_uninstall"]:
            upgrade.uninstall()
        elif len(args) in (2, 3) and args[2:] in ([], ["update"]):
            upgrade.install(args[1], update=bool(args[2:]))
        else:
            raise Error("unsupported")
        return 0
    installation.check()
    if args == ["_check"]:
        from dotcharm.i18n import catalog
        from dotcharm.service.socket import serve
        from dotcharm.cli import main
        Settings(layout).read("en")
        for language in LANGUAGES:
            catalog(layout, language)
        if not (layout.bundle / "server").is_file():
            from dotcharm.desktop.app import start
        return 0
    if args == ["_service"]:
        import asyncio
        from dotcharm.service.socket import serve
        asyncio.run(serve(layout))
        return 0
    client = Client(layout, server, installation)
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
    except (OSError, ValueError, TypeError, ImportError, subprocess.SubprocessError):
        print("Could not start Dot charm.", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)

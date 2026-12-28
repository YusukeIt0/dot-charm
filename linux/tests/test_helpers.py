"""Exercise both helper pipes with disposable local programs."""
import asyncio
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from dotcharm.host import helpers
from dotcharm.host.events import parse
from dotcharm.paths import Layout
from dotcharm.protocol import Error


PAIR = {"tunnelID": "tunnel_" + "a" * 16, "apiKey": "sk-" + "b" * 20}


class EventValidation(unittest.TestCase):
    def test_states_and_links(self):
        url = "https://login.tailscale.com/a/example?x=1&y=2"
        for state in ("permission", "signin"):
            self.assertEqual(parse("network", json.dumps(dict(state=state, link=url)).encode() + b"\n"),
                             dict(state=state, link=url))
        for state in ("approval", "signature"):
            self.assertEqual(parse("network", json.dumps(dict(state=state)).encode() + b"\n"),
                             dict(state=state, link="https://console.tailscale.com/admin/machines"))
        for link in ("https://login.tailscale.com", "http://login.tailscale.com/a",
                     "https://login.tailscale.com.evil.test/a", "https://user@login.tailscale.com/a",
                     "https://login.tailscale.com:443/a", url + "\\example", url + "\r", None):
            with self.assertRaises(ValueError):
                parse("network", json.dumps(dict(state="signin", link=link)).encode() + b"\n")

    def test_reject_unknown_or_malformed_output(self):
        for changes in (dict(percent=True), dict(percent=101), dict(percent=-1),
                        dict(offer=2**32), dict(offer=0), dict(offer=1.0),
                        dict(watch="other"), dict(watchUpdate=[]), dict(pet=None),
                        dict(state="other"), dict(debug="private"), dict(link="private")):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                parse("network", json.dumps(dict({"state": "ready"}, **changes)).encode() + b"\n")
        for line in (b'{"state":"ready","state":"signin"}\n', b'{"state":"ready"}', b'[]\n', b'\xff\n'):
            with self.assertRaises(ValueError):
                parse("network", line)
        for line in (b"confirmed", b"confirmed\r\n", b"private\n"):
            with self.assertRaises(ValueError):
                parse("dot", line)


class HelperPipes(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.layout = Layout(root, root, root / "config")
        self.layout.helper("network").parent.mkdir()
        self.events = asyncio.Queue()

        async def receive(name, generation, event):
            self.events.put_nowait((name, generation, event))

        self.helpers = helpers.Helpers(self.layout, receive)
        for name in ("network", "dot"):
            self.addAsyncCleanup(self.helpers.stop, name)

    def script(self, name, source):
        path = self.layout.helper(name)
        path.write_text(f"#!{sys.executable}\nimport json, os, sys, time\n" + source)
        path.chmod(0o700)

    async def next(self, name, event):
        source, generation, got = await asyncio.wait_for(self.events.get(), 3)
        self.assertEqual((source, got), (name, event))
        return generation

    async def test_dot_private_credentials_and_eof(self):
        self.script("dot", f"""
assert len(sys.argv) == 1 and "IGNORED" not in os.environ
assert os.environ["CHARM_RESULT_PENDING"] == "待機"
assert os.environ["CHARM_RESULT_UNKNOWN"] == "不明"
assert os.environ["XDG_CONFIG_HOME"] == {str(self.layout.config)!r}
assert json.loads(sys.stdin.readline()) == {PAIR!r}
assert all(v not in os.environ.values() for v in {PAIR!r}.values())
print("waiting", flush=True)
assert sys.stdin.readline() == "refresh-pet\\n"
print("fetchPet", flush=True)
assert sys.stdin.read() == ""
open(os.path.join(os.environ["HOME"], "eof"), "w").close()
""")
        with patch.dict(os.environ, IGNORED="private"):
            await self.helpers.start_dot(PAIR, "待機", "不明")
        generation = await self.next("dot", "waiting")
        self.assertTrue(self.helpers.running("dot"))
        self.assertTrue(self.helpers.current("dot", generation))
        for command in ("refresh", "refresh-pet\n", "install-watch 25"):
            with self.assertRaises(Error):
                await self.helpers.send("dot", command)
        await self.helpers.send("dot", "refresh-pet")
        await self.next("dot", "fetchPet")
        await self.helpers.stop("dot")
        self.assertFalse(self.helpers.current("dot", generation))
        self.assertTrue((self.layout.home / "eof").exists())
        self.assertTrue(self.events.empty())

    async def test_network_commands_and_exit(self):
        self.script("network", """
assert os.environ["TS_NO_LOGS_NO_SUPPORT"] == "true"
assert len(sys.argv) == 1
print('{"state":"preparing","percent":40}', flush=True)
assert sys.stdin.readline() == "refresh\\n"
print('{"state":"ready","watch":"recent","offer":26,"pet":"delivered"}', flush=True)
assert sys.stdin.readline() == "install-watch 26\\n"
print('{"state":"ready","watchUpdate":"watchConnecting"}', flush=True)
""")
        await self.helpers.start_network()
        await self.next("network", dict(state="preparing", percent=40))
        for command in ("refresh-pet", "refresh\nrefresh", "install-watch 0", "install-watch -1",
                        "install-watch 012", "install-watch 4294967296", "install-watch 26\n"):
            with self.assertRaises(Error):
                await self.helpers.send("network", command)
        await self.helpers.send("network", "refresh")
        await self.next("network", dict(state="ready", watch="recent", offer=26, pet="delivered"))
        await self.helpers.send("network", "install-watch 26")
        await self.next("network", dict(state="ready", watchUpdate="watchConnecting"))
        await self.next("network", None)

    async def test_startup_timeout_and_bad_output(self):
        with self.assertRaisesRegex(Error, "^service$"):
            await self.helpers.start_network()
        self.script("network", """print('{"state":"checking"}', flush=True)
sys.stdin.read()
""")
        with patch.dict(helpers._START, network=0.6, dot=0.1):
            await self.helpers.start_network()
            await self.next("network", {"state": "checking"})
            await self.next("network", None)
            self.script("dot", "sys.stdin.read()")
            await self.helpers.start_dot(PAIR, "", "")
            await self.next("dot", None)
        for source in ("print('private')", "sys.stdout.write('confirmed')", "print('x' * 200000)"):
            self.script("dot", "sys.stdin.readline()\n" + source)
            await self.helpers.start_dot(PAIR, "", "")
            await self.next("dot", None)
            await self.helpers.stop("dot")

    async def test_stop_during_delivery_and_restart(self):
        lock, entered = asyncio.Lock(), asyncio.Event()
        calls = []

        async def receive(name, generation, event):
            entered.set()
            async with lock:
                if self.helpers.current(name, generation):
                    calls.append(event)
                    await self.helpers.stop(name)
                    self.events.put_nowait((name, generation, event))

        self.helpers = helpers.Helpers(self.layout, receive)
        self.addAsyncCleanup(self.helpers.stop, "network")
        self.script("network", """print('{"state":"ready"}', flush=True)
sys.stdin.read()
""")
        async with lock:
            await self.helpers.start_network()
            await asyncio.wait_for(entered.wait(), 3)
            await asyncio.wait_for(self.helpers.stop("network"), 3)
            await self.helpers.start_network()
        await self.next("network", dict(state="ready"))
        self.assertEqual(calls, [dict(state="ready")])
        self.assertFalse(self.helpers.running("network"))

    async def test_rejection_and_stuck_process(self):
        self.script("dot", "sys.stdin.readline()\nprint('keyRejected', flush=True)\n")
        await self.helpers.start_dot(PAIR, "", "")
        await self.next("dot", "keyRejected")
        await self.helpers.stop("dot")
        self.script("network", """print('{"state":"ready"}', flush=True)
sys.stdin.read()
time.sleep(60)
""")
        await self.helpers.start_network()
        await self.next("network", dict(state="ready"))
        with patch.object(helpers, "_EXIT", 0.5):
            await asyncio.wait_for(self.helpers.stop("network"), 3)
        self.assertFalse(self.helpers.running("network"))
        self.assertTrue(self.events.empty())

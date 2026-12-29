"""Exercise the shared service without a real Secret Service, tunnel or watch."""
import asyncio
from dataclasses import asdict, replace
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from dotcharm.client import Client
from dotcharm.core.session import Preferences, Relay
from dotcharm.host.settings import Settings
from dotcharm.paths import Layout
from dotcharm.protocol import Error
from dotcharm.service.session import Session
from dotcharm.service.socket import serve


def pair(char="a"):
    return {"tunnelID": "tunnel_" + char * 16, "apiKey": "sk-" + char * 26}


class LayoutFixture:
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name)
        self.layout = Layout(base, base, base)
        self.layout.prepare()
        self.settings = Settings(self.layout)
        resources = Path(__file__).resolve().parents[2] / "mac" / "Resources"
        self.layout.resources.symlink_to(resources)


class Persistence(LayoutFixture, unittest.TestCase):
    def test_interrupted_write(self):
        p = Preferences("ja", stopped=True, paired=True, slot="c" * 32, resume=True)
        self.settings.write(p)
        with patch("os.replace", side_effect=OSError), self.assertRaises(Error):
            self.settings.write(replace(p, stopped=False))
        self.assertEqual(self.settings.read("en"), p)
        self.assertEqual([*self.layout.root.iterdir()], [self.settings.path])
        self.assertEqual(self.settings.path.stat().st_mode & 0o777, 0o600)

    def test_reject_unknown_incomplete_or_unsafe_settings(self):
        p = asdict(Preferences("de"))
        for value in [dict(p, version=2), dict(p, stopped=1), dict(p, language="../"),
                      dict(p, extra=True), dict(p, resume=True), {}, [], dict(p, slot="bad")]:
            text = json.dumps(value)
            self.settings.path.write_text(text)
            self.settings.path.chmod(0o600)
            with self.assertRaises(Error):
                Session(self.layout)
            self.assertEqual(self.settings.path.read_text(), text)
        self.settings.path.write_text(json.dumps(p))
        self.settings.path.chmod(0o644)
        with self.assertRaises(Error):
            self.settings.read("en")

    def test_server_rotation_drops_consent_but_keeps_bookmarks_and_stop(self):
        (self.layout.bundle / "server").touch()
        before = Preferences("ko", slot="a"*32, stopped=True, paired=True, resume=True)
        self.settings.write(before)
        with patch("dotcharm.host.secrets.server_credential", return_value=None):
            retained = Session(self.layout)
            status = retained.status()
            self.assertTrue(status["saved"] and status["paired"] and status["stopped"])
            self.assertEqual(status["error"], "storage")
            self.assertFalse(status["autoDot"])
            self.assertFalse(retained.helpers.running("dot"))
        self.assertEqual(self.settings.read("en"), before)
        with patch("dotcharm.host.secrets.server_credential", return_value=("b"*32, pair("b"))):
            session = Session(self.layout)
        self.assertEqual(session.prefs, replace(before, slot="b"*32, resume=False))


class Service(LayoutFixture, unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        super().setUp()
        self.layout.helper("network").parent.mkdir()
        self.helper("network", """
import sys
print('{"state":"ready","watch":"recent","offer":18}', flush=True)
for line in sys.stdin:
    print('{"state":"offline"}', flush=True)
    print('{"state":"ready","watch":"recent","offer":18}', flush=True)
""")
        self.helper("dot", """
import json, sys
assert json.loads(sys.stdin.readline()).keys() == {"apiKey","tunnelID"}
print("waiting", flush=True)
print("confirmed", flush=True)
for line in sys.stdin:
    if line.strip() == 'refresh-pet':
        print("fetchPet", flush=True)
        print("petDone", flush=True)
""")
        self.helper("watch", """
import json, sys
command = json.load(sys.stdin)
result = {"State":"detected", "Port":"/dev/ttyACM3", "Selection":"e"*64}
if command["Action"] == "inspect":
    result = {"State":"current", "Selection":"f"*64}
print(json.dumps(result))
""")
        self.db = {}
        desktop = patch("dotcharm.host.secrets.Desktop")
        store = desktop.start().return_value
        self.addCleanup(desktop.stop)
        store.load.side_effect = self.db.__getitem__
        store.remove.side_effect = self.db.pop
        store.save.side_effect = self.save
        routes = patch("dotcharm.service.session.watch_routes")
        self.routes = routes.start()
        self.addCleanup(routes.stop)
        self.session = Session(self.layout)

    def save(self, value):
        slot = value["tunnelID"][-1] * 32
        self.db[slot] = value
        return slot

    def helper(self, name, body):
        tool = self.layout.helper(name)
        tool.write_text("#!" + sys.executable + "\n" + body)
        tool.chmod(0o700)

    async def asyncTearDown(self):
        await self.session.close()

    async def wait(self, key, value):
        async with asyncio.timeout(8):
            while (await self.session.request("status"))[key] != value:
                await asyncio.sleep(0.02)

    async def test_setup_drop_reconnect_restart_stop_and_replace(self):
        s = self.session
        await s.start()
        self.assertFalse(s.helpers.running("network"))
        await s.request("language", language="ja")
        await s.request("connect")
        await self.wait("state", "ready")
        self.assertEqual(s.status()["offer"], 0)
        with self.assertRaisesRegex(Error, "expired"):
            await s.request("install-watch", offer=18)
        with self.assertRaisesRegex(Error, "pairing"):
            await s.request("dot-save", pair=pair(), replacing=False)
        await s.request("usb", action="inspect", view="x"*32)
        for op in ("quit", "stop", "install-watch"):
            with self.assertRaisesRegex(Error, "busy"):
                await s.request(op)
        await self.wait("paired", True)
        await s.request("dot-save", pair=pair(), replacing=False)
        await self.wait("autoDot", True)
        await s.request("refresh-pet")
        await self.wait("sync", "done")
        with self.assertRaisesRegex(Error, "expired"):
            await s.request("install-watch", offer=17)
        await s.request("refresh")
        await self.wait("state", "ready")
        self.assertEqual(s.chat.sync, "done")  # A relay flap did not restart Dot.
        await s.close()
        self.session = s = Session(self.layout)
        await s.start()
        await self.wait("dot", "confirmed")
        self.assertEqual(s.prefs.language, "ja")
        await s.request("stop")
        await s.close()
        self.session = s = Session(self.layout)
        await s.start()
        self.assertTrue(s.status()["stopped"])
        self.assertFalse(s.helpers.running("network"))
        with self.assertRaisesRegex(Error, "confirm"):
            await s.request("dot-save", pair=pair("b"), replacing=False)
        with patch("os.replace", side_effect=OSError), self.assertRaisesRegex(Error, "settings"):
            await s.request("dot-save", pair=pair("b"), replacing=True)
        self.assertEqual(list(self.db.values()), [pair()])
        await s.request("dot-save", pair=pair("b"), replacing=True)
        self.assertTrue(s.status()["stopped"])
        self.assertFalse(s.prefs.resume)
        self.assertEqual(list(self.db.values()), [pair("b")])
        self.assertNotIn("apiKey", self.settings.path.read_text() + json.dumps(s.status()))
        await s.request("connect")
        await self.wait("state", "ready")
        self.assertEqual(s.chat.dot, "idle")

    async def test_offline_route_change_refreshes_only_the_live_relay(self):
        self.helper("network", """
import sys
print('{"state":"offline"}', flush=True)
print('{"state":"offline"}', flush=True)
for line in sys.stdin:
    assert line.strip() == "refresh"
    print('{"state":"ready","watchUpdate":"watchUpdating"}', flush=True)
""")
        s = self.session
        await s.request("connect")
        await self.wait("state", "offline")
        await asyncio.sleep(0)
        self.routes.assert_awaited_once()
        retry, = self.routes.call_args.args
        s.chat.dot = "waiting"
        before = s.prefs
        with patch.object(s.helpers, "send", wraps=s.helpers.send) as send:
            for state in ("inspecting", "writing", "restoring"):
                s.usb.state = state
                await retry()
            s.usb.state = "unplugged"
            send.assert_not_awaited()
            await retry()
            await self.wait("state", "ready")
            self.assertIsNone(s.route_task)
            await retry()  # A stale notification cannot interfere with an update.
            send.assert_awaited_once_with("network", "refresh")
        self.assertEqual(s.relay.watchUpdate, "watchUpdating")
        self.assertEqual(s.chat.dot, "waiting")
        self.assertEqual(s.prefs, before)

    async def test_offline_monitor_stops_with_the_session(self):
        s = self.session
        started = asyncio.Event()

        async def watch(retry):
            started.set()
            await asyncio.Future()

        self.routes.side_effect = watch
        with patch.object(s.helpers, "current", return_value=True), \
                patch.object(s.helpers, "running", return_value=True), \
                patch.object(s.helpers, "send") as send:
            for action in ("stop", "cancel", "quit"):
                started.clear()
                s.commit(Preferences("en", network=True))
                await s.receive("network", 1, {"state": "offline"})
                await asyncio.wait_for(started.wait(), 1)
                task = s.route_task
                retry, = self.routes.call_args.args
                await s.request(action)
                if action == "quit":
                    await retry()
                    await s.close()
                self.assertTrue(task.cancelled())
                self.assertIsNone(s.route_task)
                await retry()
                self.assertEqual(s.chat.dot, "idle")
                send.assert_not_awaited()

    async def test_route_hint_preserves_offline_state_if_the_helper_fails(self):
        s = self.session
        s.commit(Preferences("en", network=True))
        s.relay = Relay("offline")
        with patch.object(s.helpers, "send", side_effect=Error("service")) as send, \
                patch.object(s.helpers, "start_network") as start:
            await s._retry_offline()
            send.assert_not_awaited()
            with patch.object(s.helpers, "running", return_value=True):
                await s._retry_offline()
                send.assert_awaited_once_with("network", "refresh")
            start.assert_not_awaited()
        self.assertEqual(s.relay.state, "offline")

    async def test_ready_during_usb_resumes_once_when_it_finishes(self):
        s = self.session
        slot = self.save(pair())
        s.commit(replace(s.prefs, network=True, slot=slot, paired=True, resume=True))
        s.usb.state = "inspecting"
        with patch.object(s.helpers, "current", return_value=True):
            await s.receive("network", 1, {"state": "ready"})
        self.assertEqual(s.chat.dot, "idle")
        await s.usb_completed("usbRetry")
        await self.wait("dot", "confirmed")

    async def test_leaving_watch_page_preserves_another_views_confirmation(self):
        s = self.session
        for offer in ("install", "blank", "recover", "update"):
            s.usb.state, s.usb.view = offer, "b"*32
            result = await s.request("usb", action="cancel", view="a"*32)
            self.assertEqual(result["usb"], "detected")
            self.assertEqual((await s.request("status", view="b"*32))["usb"], offer)
            with patch.object(s.usb.watch, "perform", return_value="restored") as write:
                await s.request("usb", action=offer, view="b"*32)
                await s.usb.finish()
                self.assertEqual(write.call_args.args[0], offer)
        for view, action in (("b", "cancel"), ("a", "cancel-all")):
            s.usb.state, s.usb.view = "install", "b"*32
            await s.request("usb", action=action, view=view*32)
            self.assertIsNone(s.usb.view)

    async def test_two_views_cannot_confirm_each_others_inspection(self):
        s = self.session
        s.usb.state = "recover"
        s.usb.view = "b"*32
        with self.assertRaisesRegex(Error, "confirm"):
            await s.request("usb", action="recover", view="a"*32)
        self.assertIsNone(s.usb.task)
        for offer in ("install", "blank", "recover", "update"):
            s.usb.state = offer
            with patch.object(s.usb.watch, "detect", return_value=offer):
                polled = await s.request("usb", action="detect", view="a"*32)
                self.assertEqual(polled["usb"], "detected")
                self.assertEqual((await s.request("status", view="b"*32))["usb"], offer)
        with patch.object(s.usb.watch, "perform", side_effect=["recover", "restored"]):
            await s.request("usb", action="inspect", view="a"*32)
            await s.usb.finish()
            self.assertEqual((await s.request("status", view="a"*32))["usb"], "recover")
            self.assertEqual((await s.request("status", view="b"*32))["usb"], "detected")
            await s.request("usb", action="recover", view="a"*32)
            await s.usb.finish()
            self.assertEqual(s.usb.state, "restored")

    async def test_save_survives_launch_failure_and_cancel_preserves_network(self):
        s = self.session
        s.commit(Preferences("en", paired=True))
        await s.request("connect")
        await self.wait("state", "ready")
        with patch.object(s.helpers, "start_dot", side_effect=Error("service")):
            result = await s.request("dot-save", pair=pair(), replacing=False)
        self.assertTrue(result["saved"])
        self.assertEqual(result["dot"], "failed")
        self.assertEqual(result["error"], "service")
        await s.request("dot-connect")
        await s.request("dot-cancel")
        self.assertEqual(s.chat.dot, "idle")
        self.assertTrue(s.helpers.running("network"))
        self.assertFalse(s.prefs.resume)
        await s.request("dot-connect")
        await self.wait("dot", "confirmed")
        self.assertEqual(s.error, "")

    async def test_explicit_repair_of_a_missing_desktop_key(self):
        s = self.session
        s.commit(Preferences("fr", stopped=True, paired=True, slot="d"*32, resume=True))
        with patch.object(s.keys.desktop, "save", side_effect=Error("storage")):
            with self.assertRaisesRegex(Error, "storage"):
                await s.request("dot-save", pair=pair(), replacing=True)
        self.assertEqual(self.settings.read("en"), s.prefs)
        self.assertEqual(s.prefs.slot, "d"*32)
        with patch.object(s.keys.desktop, "remove", side_effect=Error("storage")):
            status = await s.request("dot-save", pair=pair(), replacing=True)
        self.assertFalse(status["autoDot"])
        self.assertEqual(self.settings.read("en").slot, "a"*32)
        self.assertTrue(status["stopped"])

    async def test_unlocked_entry_can_be_retried_without_replacement(self):
        s = self.session
        s.relay = Relay("ready")
        s.commit(Preferences("ja", paired=True, resume=True, network=True, slot=self.save(pair())))
        with patch.object(s.keys.desktop, "load", side_effect=Error("storage")):
            await s.receive("network", 0, None)  # stale notification is ignored
            with self.assertRaisesRegex(Error, "storage"):
                await s.request("dot-connect")
        s.error = "storage"
        self.assertEqual((await s.request("dot-connect"))["error"], "")
        await self.wait("dot", "confirmed")
        self.assertEqual(s.prefs.slot, "a"*32)

    async def test_quit_waits_for_slow_child_before_next_launch(self):
        self.helper("network", """
import sys, time
print('{"state":"ready"}', flush=True)
sys.stdin.read()
time.sleep(1)
""")
        self.settings.write(Preferences("fr", network=True))
        client = Client(self.layout)
        first = asyncio.create_task(serve(self.layout))
        async with asyncio.timeout(5):
            while not self.layout.socket.exists():
                await asyncio.sleep(0.01)
            while (await asyncio.to_thread(client.request, "status"))["state"] != "ready":
                await asyncio.sleep(0.01)
        await asyncio.to_thread(client.request, "quit")
        self.assertTrue(first.done())
        await first
        loop = asyncio.get_running_loop()
        launches = []
        def launch():
            launches.append(asyncio.run_coroutine_threadsafe(serve(self.layout), loop))
        with patch.object(client, "_start", side_effect=launch):
            status = await asyncio.to_thread(client.request, "status")
        self.assertEqual(status["language"], "fr")
        await asyncio.to_thread(client.request, "quit")
        await asyncio.wrap_future(launches[0])

    async def test_unknown_version_while_running(self):
        self.settings.path.write_bytes(b'{"version":2}')
        self.settings.path.chmod(0o600)
        with self.assertRaises(Error):
            await self.session.request("language", language="it")
        self.assertEqual(self.settings.path.read_bytes(), b'{"version":2}')

    async def test_one_owner_and_no_signin_link_in_status(self):
        self.helper("network", """
import sys
print('{"state":"signin","link":"https://login.tailscale.com/test"}', flush=True)
sys.stdin.read()
""")
        server = asyncio.create_task(serve(self.layout))
        async with asyncio.timeout(5):
            while not self.layout.socket.exists():
                await asyncio.sleep(0.01)
        a, b = Client(self.layout), Client(self.layout)
        try:
            with self.assertRaises(BlockingIOError):
                await serve(self.layout)
            await asyncio.to_thread(a.request, "connect")
            async with asyncio.timeout(5):
                while (await asyncio.to_thread(b.request, "status"))["state"] != "signin":
                    await asyncio.sleep(0.02)
            self.assertNotIn("link", await asyncio.to_thread(a.request, "status"))
            self.assertEqual((await asyncio.to_thread(b.request, "login"))["link"],
                             "https://login.tailscale.com/test")
            await asyncio.to_thread(b.request, "stop")
            self.assertTrue((await asyncio.to_thread(a.request, "status"))["stopped"])
        finally:
            await asyncio.to_thread(b.quiesce)
            await server
        self.assertFalse(self.layout.socket.exists())
        with self.assertRaisesRegex(Error, "closed"):
            await asyncio.to_thread(a.request, "status", launch=False)


class Wireless(unittest.TestCase):
    def test_only_matching_recent_offer(self):
        for watch in ("silent", "unknown"):
            self.assertFalse(Relay("ready", watch, offer=1).may_install(1))
        for progress in ("watchCharge", "watchBusy", "watchUnconfirmed", "watchRestarting"):
            self.assertFalse(Relay("ready", "recent", progress, 1).may_install(1))
        for retry in ("watchFailed", "watchOffline"):
            self.assertTrue(Relay("ready", "recent", retry, 1).may_install(1))
        active = Relay("ready", "recent", offer=1)
        self.assertFalse(active.may_install(True))
        self.assertTrue(active.may_install(1))

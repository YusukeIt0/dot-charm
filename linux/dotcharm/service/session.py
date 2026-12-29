"""Coordinate one relay, one conversation and one USB task for both front ends."""
import asyncio
from dataclasses import asdict, replace

from ..core.session import ACTIVE, UPDATING, Conversation, Relay
from ..host.helpers import Helpers
from ..host.routes import watch_routes
from ..host.settings import Settings
from ..i18n import catalog, default_language
from ..protocol import Error
from .credentials import Keys
from .usb import USB


class Session:
    def __init__(self, layout):
        self.layout = layout
        self.lock = asyncio.Lock()
        self.settings = Settings(layout)
        self.keys = Keys(layout, self.settings)
        self.prefs = self.settings.read(default_language())
        self.commit(self.keys.enroll(self.prefs))
        self.relay = Relay()
        self.route_task = None
        self.chat = Conversation()
        self.usb = USB(layout, self.usb_completed)
        self.defer_resume = False
        self.helpers = Helpers(layout, self.receive)
        self.error = ""
        self.quitting = False

    def commit(self, prefs):
        if prefs != self.prefs:
            # Refuse a stale writer if a newer format appeared while running.
            if self.settings.read(self.prefs.language) != self.prefs:
                raise Error("settings")
            self.settings.write(prefs)
            self.prefs = prefs

    def status(self, view=None):
        p = self.prefs
        relay = asdict(self.relay)
        del relay["link"]
        if self.chat.dot != "confirmed":
            relay["offer"] = 0
        return dict(relay, dot=self.chat.dot, sync=self.chat.sync, usb=self.usb.state_for(view),
                    build=self.layout.bundle.name if self.layout.bundle.name.startswith("build-") else "",
                    language=p.language, stopped=p.stopped, paired=p.paired, saved=bool(p.slot),
                    autoDot=p.resume and not self.keys.unavailable, server=self.keys.server,
                    error="storage" if self.keys.unavailable else self.error)

    @property
    def ready(self):
        return not self.prefs.stopped and self.relay.state == "ready"

    async def start(self):
        if self.prefs.network:
            try:
                await self._connect()
            except Error as exc:
                self.error = str(exc)

    async def _set_relay(self, relay):
        self.relay = relay
        if relay.may_retry(self.prefs):
            if self.route_task is None:
                self.route_task = asyncio.create_task(watch_routes(self._retry_offline))
        elif self.route_task is not None:
            self.route_task.cancel()
            await asyncio.gather(self.route_task, return_exceptions=True)
            self.route_task = None

    async def _retry_offline(self):
        async with self.lock:
            if (self.quitting or self.usb.busy or not self.relay.may_retry(self.prefs)
                    or not self.helpers.running("network")):
                return
            # Only the running relay can confirm recovery. Leave its status,
            # the user's choices and the live Dot transport untouched.
            try:
                await self.helpers.send("network", "refresh")
            except Error:
                pass  # Normal polling and the helper's exit handler still apply.

    async def _connect(self):
        await self._set_relay(Relay("checking"))
        try:
            if self.helpers.running("network"):
                await self.helpers.send("network", "refresh")
            else:
                await self.helpers.start_network()
        except Error:
            self.relay = Relay("unavailable")
            raise

    async def _disconnect(self):
        await self._set_relay(Relay())
        await self.helpers.stop("dot")
        await self.helpers.stop("network")
        self.chat = Conversation()
        self.usb.cancel()
        self.defer_resume = False

    async def close(self):
        self.quitting = True
        await self.usb.finish()
        async with self.lock:
            await self._disconnect()

    async def usb_completed(self, state):
        async with self.lock:
            self.usb.state = state
            try:
                if state in ("current", "installed"):
                    self.commit(replace(self.prefs, paired=True))
                    if self.error == "settings":
                        self.error = ""
                if self.defer_resume and self.ready and not self.quitting:
                    await self._resume()
            except Error as exc:
                self.error = str(exc)
                if not self.prefs.paired:
                    self.usb.cancel()
            finally:
                self.defer_resume = False

    async def _resume(self):
        if self.chat.dot == "confirmed":
            self.commit(replace(self.prefs, resume=True))
        elif self.prefs.resume and not self.keys.unavailable and self.chat.dot != "keyRejected":
            await self._dot()

    async def _dot(self):
        if not self.ready:
            raise Error("offline")
        if not self.prefs.paired:
            raise Error("pairing")
        if self.chat.dot in ACTIVE:
            return
        self.chat = Conversation("starting")
        try:
            pair = await self.keys.load(self.prefs.slot)
            if self.error == "storage":
                self.error = ""
            strings = catalog(self.layout, self.prefs.language)
            await self.helpers.start_dot(pair, strings["resultPending"], strings["resultUnknown"])
        except Error:
            self.chat = Conversation("failed")
            raise

    async def receive(self, name, generation, event):
        async with self.lock:
            if self.quitting or not self.helpers.current(name, generation):
                return
            try:
                if name == "network":
                    was_ready = self.ready
                    await self._set_relay(Relay(**event) if event else Relay("unavailable"))
                    # Relay changes never interrupt a live Dot transport.
                    if self.ready and not was_ready:
                        if self.usb.busy:
                            self.defer_resume = True
                        else:
                            await self._resume()
                else:
                    self.chat.receive(event)
                    if self.chat.dot in ("failed", "keyRejected"):
                        await self.helpers.stop("dot")
                    if self.chat.dot == "confirmed" and self.ready:
                        self.commit(replace(self.prefs, resume=True))
                        self.error = ""
            except Error as exc:
                self.error = str(exc)

    async def request(self, op, **args):
        async with self.lock:
            if self.quitting:
                raise Error("service")
            view = args.get("view")
            if op == "status":
                return self.status(view)
            if self.usb.busy or self.relay.watchUpdate in UPDATING:
                raise Error("busy")
            if op == "login":
                if not self.relay.link:
                    raise Error("offline")
                return dict(self.status(view), link=self.relay.link)
            if op == "dot-id":
                pair = await self.keys.load(self.prefs.slot)
                return dict(self.status(view), tunnelID=pair["tunnelID"])
            await self._act(op, args)
            return self.status(view)

    async def _act(self, op, args):
        if op == "quit":
            self.quitting = True
        elif op in ("stop", "cancel"):
            stopped = op == "stop" or self.prefs.stopped or self.prefs.resume
            self.commit(replace(self.prefs, network=False, stopped=stopped))
            await self._disconnect()
        elif op in ("connect", "refresh"):
            if op == "refresh" and not self.prefs.network:
                raise Error("stopped")
            self.commit(replace(self.prefs, network=True, stopped=False))
            self.error = ""
            await self._connect()
        elif op == "language":
            self.commit(replace(self.prefs, language=args.get("language")))
        elif op == "usb":
            await self.usb.request(args.get("action"), self.prefs, self.ready, args.get("view"))
        elif op == "dot-save":
            if not self.prefs.paired:
                raise Error("pairing")
            await self.keys.save(self.prefs, args.get("pair"), args.get("replacing"), self.commit)
            await self.helpers.stop("dot")
            self.chat = Conversation()
            self.error = ""
            if self.ready:
                # The key is committed. Report launch failure separately so
                # clients offer reconnect rather than another initial save.
                try:
                    await self._dot()
                except Error as exc:
                    self.error = str(exc)
        elif op == "dot-cancel":
            if self.chat.dot != "confirmed":
                await self.helpers.stop("dot")
                self.chat = Conversation()
        elif op == "dot-connect":
            if self.ready and self.chat.dot == "enableVoice":
                await self.helpers.stop("dot")
                self.chat = Conversation()
            await self._dot()
        elif op == "refresh-pet":
            self.chat.request_pet()
            try:
                await self.helpers.send("dot", "refresh-pet")
            except Error:
                self.chat.sync = "failed"
                raise
        elif op == "install-watch":
            if self.chat.dot != "confirmed" or not self.relay.may_install(args.get("offer")):
                raise Error("expired")
            offer = self.relay.offer
            self.relay.offer, self.relay.watchUpdate = 0, "watchConnecting"
            try:
                await self.helpers.send("network", f"install-watch {offer}")
            except Error:
                self.relay.watchUpdate = "watchUnconfirmed"
                raise
        else:
            raise Error("unsupported")

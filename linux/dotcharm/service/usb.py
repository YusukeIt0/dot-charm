"""Serialize USB work without blocking status or helper events."""
import asyncio

from ..core.session import BUSY
from ..host.usb import Watch
from ..protocol import Error


class USB:
    def __init__(self, layout, completed):
        self.watch = Watch(layout)
        self.completed = completed
        self.state = "unplugged"
        self.task = None
        self.view = None

    @property
    def busy(self):
        return self.state in BUSY

    def state_for(self, view):
        # The inspection belongs to one client. Others can start their own
        # check without clearing a pending confirmation by merely polling.
        if self.state in ("install", "blank", "recover", "update") and view != self.view:
            return "detected"
        return self.state

    def cancel(self):
        self.view = None
        self.state = self.watch.cancel()

    async def request(self, action, prefs, ready, view):
        if not isinstance(view, str) or len(view) != 32:
            raise Error("unsupported")
        if self.busy:
            raise Error("busy")
        if action in ("cancel", "cancel-all"):
            # Passive navigation may only dismiss a visible offer. The
            # explicit terminal reset also covers an abandoned inspection.
            if action == "cancel-all" or self.state_for(view) == self.state:
                self.cancel()
        elif action == "detect":
            self.state = await asyncio.to_thread(self.watch.detect)
        elif action in ("inspect", "install", "blank", "update", "recover"):
            if action != "inspect" and (action != self.state or view != self.view):
                raise Error("confirm")
            # A command and an open desktop window cannot confirm each other's checks.
            self.view = view
            self.state = {"inspect": "inspecting", "recover": "restoring"}.get(action, "writing")
            self.task = asyncio.create_task(self._perform(action, prefs.language, ready))
        else:
            raise Error("unsupported")

    async def _perform(self, action, language, ready):
        try:
            state = await asyncio.to_thread(self.watch.perform, action, language, ready)
        except Exception:
            state = "usbRetry"
        await self.completed(state)

    async def finish(self):
        if self.task:
            await self.task

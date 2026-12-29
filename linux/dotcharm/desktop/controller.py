"""Only presentation and navigation. All host actions go through Client."""
from concurrent.futures import ThreadPoolExecutor
from time import monotonic

from gi.repository import GLib

from ..i18n import catalog, default_language
from ..protocol import Error
from . import dashboard, flow, setup
from .dot import DotForm
from .tray import Tray
from .updates import UpdateChecks
from .window import Window
from .widgets import button, column, label


class Controller:
    def __init__(self, app, client):
        self.app, self.client = app, client
        self.can_manage = client.can_manage()
        self.relaunch_background = None
        self.updates = UpdateChecks(GLib, client.check_update, self._checked_update)
        self.checking_update = False
        self.update_offer = None
        self.worker = ThreadPoolExecutor(max_workers=1)
        self.window = Window(app, self)
        self.tray = Tray(self)
        self.dot = DotForm()
        self.s = {}
        self.t = catalog(client.layout, default_language())
        version = client.layout.resources / "version"
        self.version = version.read_text().strip() if version.is_file() else "dev"
        self.page = self.rendered = None
        self.maintenance = self.registering = self.waiting_browser = self.login_pending = False
        self.pending = self.polling = self.closed = False
        self.timer = self.poll_interval = None

    def start(self, silent):
        self.window.replace(label(self.t["checking"]), True)
        if self.can_manage:
            self.updates.check()
        if not silent:
            self.show()
        self.call("status")

    def _schedule_poll(self):
        # Keep the tray in sync while hidden, with faster feedback during work.
        active = (self.window.widget.get_visible() or flow.busy(self.s)
                  or self.s["state"] in ("checking", "preparing")
                  or self.s["dot"] in ("starting", "waiting") or self.s["sync"] == "checking")
        interval = 900 if active else 5000
        if interval != self.poll_interval:
            if self.timer:
                GLib.source_remove(self.timer)
            self.timer = GLib.timeout_add(interval, self._tick)
            self.poll_interval = interval

    def _tick(self):
        if self.closed:
            return False
        if not self.s or self.pending or self.polling:
            return True
        # Never restart a service explicitly quit from the terminal.
        detect = (self.window.widget.get_visible() and self.page == "watch"
                  and not flow.busy(self.s))
        self._submit("usb" if detect else "status", None,
                     {"action": "detect"} if detect else {}, poll=True)
        return True

    def call(self, op, then=None, **params):
        if not self.closed and not self.pending:
            self._submit(op, then, params, poll=False)

    def _submit(self, op, then, params, poll):
        if poll:
            self.polling = True
        else:
            self.pending = True
            self.window.container.set_sensitive(False)
        task = self.worker.submit(self.client.request, op, launch=not poll, **params)
        task.add_done_callback(lambda future: GLib.idle_add(self._finish, future, op, then, poll))

    def _finish(self, task, op, then, poll):
        if self.closed:
            return False
        if poll:
            self.polling = False
            if self.pending:
                return False
        else:
            self.pending = False
            self.window.container.set_sensitive(True)
        try:
            status = task.result()
        except Error as exc:
            code = str(exc)
            if code == "replaced":
                self._relaunch(background=not self.window.widget.get_visible())
            elif code == "closed":
                self.close()
            elif poll and op == "usb" and code == "busy":
                # A terminal may have claimed the device since our last poll.
                self._submit("status", None, {}, poll=True)
            elif not self.s or (poll and code == "service"):
                self.s = {}
                self.window.report("")
                self.page = self.rendered = None
                self.dot.reset()
                self.window.replace(column(label(self.t["serviceError"]),
                                           button(self.t["again"], lambda: self.call("status"), "primary")), True)
                self.show()
            elif not poll:
                self.error("dotSaveError" if op == "dot-save" and code == "storage" else code)
            return False
        if op == "quit":
            self.close()
            return False
        self._accept({k: v for k, v in status.items() if k not in ("link", "tunnelID")})
        if then:
            then(status)
        return False

    def _accept(self, snapshot):
        old = self.s
        if old == snapshot:
            return
        self.s = snapshot
        self._schedule_poll()
        if old.get("usb") != snapshot["usb"]:
            self.usb_started = monotonic()
        if old.get("language") != snapshot["language"]:
            self.t = catalog(self.client.layout, snapshot["language"])
        if old.get("state") != snapshot["state"]:
            self.waiting_browser = False
            self.registering = False
        if old.get("error") != snapshot.get("error") or old.get("language") != snapshot["language"]:
            self.window.report(self._message(snapshot["error"]) if snapshot.get("error") else "")
        page = flow.transition(self.page, old, snapshot, self.dot.editing, self.maintenance)
        if page != self.page:
            self._navigate(page)
        elif not (self.page == "dot" and self.dot.editing and
                  old.get("language") == snapshot["language"]):
            self.redraw()
        self.tray.refresh()
        if self.login_pending and snapshot["state"] != "checking":
            self.login_pending = False
            if snapshot["state"] == "signin":
                setup.open_login(self)

    def main_page(self):
        return flow.main_page(self.s)

    def go(self, page):
        if flow.busy(self.s):
            return
        if page == "dot" and not self.dot.editing and self.s["saved"] and self.s["dot"] == "idle":
            self._navigate(page)
            self.call("dot-connect")
            return
        self._navigate(page)

    def _navigate(self, page):
        if page != "settings":
            self.checking_update = False
        if self.page == "dot" and page != "dot":
            self.dot.reset()
        if page != "watch":
            self.maintenance = False
        self.page = page
        self.redraw()

    def redraw(self):
        if self.page in ("network", "watch", "wifi"):
            view = setup.view(self)
        elif self.page == "dot":
            view = self.dot.view(self)
        else:
            view = dashboard.view(self)
        self.window.replace(view, self.rendered != self.page)
        self.rendered = self.page

    def watch_setup(self):
        if not self.pending and not flow.busy(self.s):
            self.maintenance = True
            self.call("usb", action="cancel", then=lambda _: self.go("watch"))

    def update(self):
        if self._available("settings") and not self.checking_update:
            self.checking_update = True
            self.updates.check()
            self.redraw()

    def _checked_update(self, offer, failed):
        manual = self.checking_update
        self.checking_update = False
        changed = not failed and self.update_offer != offer
        if changed:
            self.update_offer = offer
        if (manual or (changed and not self.pending)) and self.page in ("home", "settings"):
            self.redraw()
        if manual and self._available("settings"):
            if offer:
                recovery = self.version == offer[0]
                prompt = self.t["resumeUpdate" if recovery else "macConfirm"]
                versions = self.version if recovery else f"{self.version} → {offer[0]}"
                self.confirm("\n\n".join((prompt, versions, self.t["macKeep"])),
                             self.t["macRestart"], lambda: self._maintain("update", offer))
            else:
                self.window.message(self.t["macFailed" if failed else "macCurrent"])

    def uninstall(self):
        self._maintain("uninstall")

    def _available(self, page):
        return (self.can_manage and self.page == page and not self.closed
                and not self.pending and not flow.busy(self.s))

    def _maintain(self, action, offer=None):
        # A poll can change the page or start showing a busy watch during confirmation.
        if not self._available("settings" if action == "update" else "uninstall"):
            return
        if action == "update" and (not offer or self.update_offer != offer):
            self.error("confirm")
            return
        self.pending = True
        self.window.container.set_sensitive(False)
        progress = "macInstalling" if action == "update" else "uninstall"
        self.window.replace(label(self.t[progress], "heading"), True)
        task = self.worker.submit(self.client.maintain, action, offer)
        task.add_done_callback(lambda future: GLib.idle_add(self._maintained, future, action))

    def _maintained(self, task, action):
        if self.closed:
            return False
        message = "macFailed" if action == "update" else "removeFailed"
        try:
            result = task.result()
        except Error as exc:
            if str(exc) == "replaced":
                self._relaunch(background=not self.window.widget.get_visible())
                return False
            message = str(exc)
        else:
            if action == "update" and result == "updated":
                self._relaunch(background=False)
                return False
            if action == "uninstall" and result == "removed":
                self.close()
                return False
            if action == "update" and result == "current":
                message = "macCurrent"
        self.pending = False
        self.window.container.set_sensitive(True)
        if message in ("macCurrent", "confirm"):
            self.update_offer = None
        self.redraw()
        if message not in ("macCurrent", "confirm"):
            # A failed swap may already have stopped the old service.
            self.call("status")
        self.window.message(self._message(message))
        return False

    def _relaunch(self, background):
        self.relaunch_background = background
        self.close()

    def show(self, *, launch=False):
        hidden = not self.window.widget.get_visible()
        self.window.widget.show()
        self.window.widget.present()
        # A launcher activation can reach the tray after a terminal quit.
        # Queue an explicit request even if an older poll is still in flight.
        if launch:
            self.call("status")
        if hidden and self.s:
            self._schedule_poll()
            if not launch:
                self._tick()

    def hide(self):
        if not self.s:
            self.close()
        elif not self.pending and not flow.busy(self.s):
            if self.page == "watch":
                self.call("usb", action="cancel")
            if self.page == "dot":
                self.dot.reset()
            self.maintenance = False
            self._navigate(self.main_page())
            self.window.widget.hide()
            self._schedule_poll()
        return True

    def close(self):
        self.closed = True
        if self.timer:
            GLib.source_remove(self.timer)
        self.updates.close()
        self.worker.shutdown(wait=False, cancel_futures=True)
        self.dot.reset()
        self.tray.close()
        self.window.widget.destroy()
        self.app.quit()

    def quit(self):
        if not self.s:
            self.close()
        elif not flow.busy(self.s):
            self.call("quit")

    def open(self, url):
        return self.window.open(url)

    def copy(self, text):
        return self.window.copy(text)

    def help(self, key):
        self.window.message(self.t[key])

    def _message(self, code):
        key = {"credentials": "dotBadKey", "storage": "dotReadError", "expired": "watchUnconfirmed",
               "settings": "settingsError", "confirm": "confirmAgain", "permission": "accessDenied",
               "unsupported": "unavailable", "pairing": "nextUSB"}.get(code, code)
        return self.t.get(key, self.t["serviceError"])

    def error(self, code):
        self.window.message(self._message(code))

    def confirm(self, message, label, callback):
        if self.window.message(message, label, self.t["cancel"]):
            callback()

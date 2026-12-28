"""A status menu for GNOME AppIndicator and Cinnamon's indicator watcher."""
import gi
gi.require_version("AyatanaAppIndicator3", "0.1")
from gi.repository import AyatanaAppIndicator3 as Indicator, Gtk

from .flow import busy
from .widgets import logo_path


def connection(s):
    if s["stopped"]:
        return "stopped"
    if s["state"] == "offline":
        return "offline"
    if s["state"] == "ready" and s["dot"] == "confirmed":
        return "connected"
    if s["state"] in ("checking", "preparing") or s["dot"] in ("starting", "waiting"):
        return "checking"
    return "notConnected"


class Tray:
    def __init__(self, ui):
        self.ui = ui
        self.indicator = Indicator.Indicator.new("dot-charm", str(logo_path(ui.client.layout)),
                                                 Indicator.IndicatorCategory.APPLICATION_STATUS)
        self.indicator.set_title("Dot charm")
        self.menu = Gtk.Menu()
        self.indicator.set_menu(self.menu)
        self.indicator.set_status(Indicator.IndicatorStatus.ACTIVE)
        self.signature = None

    def refresh(self):
        ui = self.ui
        s = ui.s
        signature = (s["language"], s["autoDot"], connection(s), busy(s), s["state"])
        if signature == self.signature:
            return
        self.signature = signature
        for widget in self.menu.get_children():
            self.menu.remove(widget)

        def add(key, action=None):
            item = Gtk.MenuItem.new_with_label(ui.t[key])
            if action:
                def activate(*_):
                    ui.show()
                    if not ui.pending and (not busy(ui.s) if ui.s else key == "quit"):
                        action()
                item.connect("activate", activate)
            else:
                item.set_sensitive(False)
            self.menu.append(item)

        configured = s["autoDot"] or s["stopped"]
        if configured:
            add(connection(s))
            self.menu.append(Gtk.SeparatorMenuItem())
        add("show", ui.show)
        if not busy(s):
            if configured:
                add("settings", lambda: ui.go("settings"))
            else:
                add("nextUSB", ui.watch_setup)
            if s["stopped"]:
                add("resume", lambda: ui.call("connect"))
            elif s["state"] != "idle":
                add("stop", lambda: ui.call("stop"))
        self.menu.append(Gtk.SeparatorMenuItem())
        add("quit", ui.quit)
        self.menu.show_all()

    def close(self):
        self.indicator.set_status(Indicator.IndicatorStatus.PASSIVE)

"""The first two setup steps and the USB maintenance view."""
from time import monotonic

from gi.repository import Gtk

from .flow import USB_BUSY
from .widgets import button, card, column, header, icon, label, row, spacer

_BROWSER = {"signin": "browser", "permission": "allow",
            "approval": "machines", "signature": "machines"}
_WRITES = {"install": "installUSB", "blank": "installUSB",
           "update": "updateUSB", "recover": "restoreUSB"}
_VERIFIED = ("installed", "current")


def _spinner():
    spinner = Gtk.Spinner()
    spinner.start()
    return spinner


def _register(ui):
    if ui.open("https://login.tailscale.com/start"):
        ui.registering = True
        ui.redraw()
    else:
        ui.error("unavailable")


def _connect(ui):
    ui.registering = ui.waiting_browser = False
    ui.login_pending = True
    ui.call("connect")


def open_login(ui, stage="signin"):
    def opened(status):
        # The relay may have advanced while the request was in flight.
        if ui.page != "network" or status["state"] != stage:
            return
        if ui.open(status["link"]):
            ui.waiting_browser = True
            ui.redraw()
        else:
            ui.error("unavailable")

    ui.call("login", then=opened)


def _network_actions(ui, stage):
    t = ui.t
    if stage == "idle":
        return row(button(t["loginExisting"], lambda: _connect(ui), "link"), spacer(),
                   button(t["registerNew"], lambda: _register(ui), "primary"))
    if stage == "registering":
        return row(button(t["reopen"], lambda: _register(ui)), spacer(),
                   button(t["loginService"], lambda: _connect(ui), "primary"))
    if stage == "ready":
        target = "watch" if not ui.s["paired"] else "dot" if ui.s["saved"] else "wifi"
        key = {"watch": "nextUSB", "dot": "nextDot", "wifi": "watchWiFiTitle"}[target]
        return row(spacer(), button(t[key], lambda: ui.go(target), "primary"))
    if stage in _BROWSER and not ui.waiting_browser:
        return row(spacer(), button(t[_BROWSER[stage]], lambda: open_login(ui, stage), "primary"))

    def request(op):
        ui.login_pending = ui.waiting_browser = False
        ui.call(op)

    if stage in ("checking", "preparing"):
        return row(spacer(), button(t["cancel"], lambda: request("cancel")))
    key = "refresh" if stage in _BROWSER or stage in ("admin", "unknown") else "again"
    op = "connect" if stage == "unavailable" else "refresh"
    return row(spacer(), button(t[key], lambda: request(op), "primary"))


def _network(ui):
    stage = ui.s["state"]
    if stage == "idle" and ui.registering:
        stage = "registering"
    help_key = {"idle": "startHelp", "registering": "startHelp", "signin": "startHelp",
                "signature": "signatureHelp", "approval": "approvalHelp",
                "permission": "permissionHelp"}.get(stage, "about")
    model = stage in ("preparing", "modelError")
    title = "Whisper small" if model else ui.t["network"]
    symbol = "audio-input-microphone-symbolic" if model else "network-wired-symbolic"
    message = ui.t[stage]
    progress = None
    if stage == "preparing":
        message += f"  {ui.s['percent']}%"
        progress = Gtk.ProgressBar(fraction=ui.s["percent"] / 100)
    if stage in ("checking", "preparing"):
        indicator = _spinner()
    elif stage in ("modelError", "admin", "offline", "unavailable", "unknown", "retry"):
        indicator = icon("dialog-warning-symbolic", 16)
    elif stage in ("approval", "signature"):
        indicator = icon("changes-prevent-symbolic", 16)
    else:
        indicator = icon("emblem-ok-symbolic" if stage == "ready" else "dialog-information-symbolic", 16)
    content = column(row(icon(symbol, 24), label(title, "heading")),
                     row(indicator, label(message, "muted", 38)), progress, gap=9)
    content.set_vexpand(True)
    content.set_valign(Gtk.Align.CENTER)
    panel = card(content)
    panel.set_size_request(-1, 132)
    return column(header(ui, 1, help_key), panel, _network_actions(ui, stage))


def _elapsed(started):
    # Recreating the widget must not reset an ongoing operation's clock.
    timer = label("0:00", "muted", 7)

    def tick(widget, _clock):
        minutes, seconds = divmod(int(monotonic() - started), 60)
        text = f"{minutes}:{seconds:02}"
        if widget.get_text() != text:
            widget.set_text(text)
        return True

    tick(timer, None)
    timer.add_tick_callback(tick)
    return row(_spinner(), timer, gap=6)


def _write(ui, action):
    def confirmed():
        if ui.page != "watch" or ui.s["usb"] != action:
            ui.error("usbRetry")
        elif action != "recover" and ui.s["state"] != "ready":
            ui.error("needsNetwork")
        else:
            ui.call("usb", action=action)

    message = ui.t["confirmInstall" if action == "install" else action]
    ui.confirm(message, ui.t[_WRITES[action]], confirmed)


def _watch(ui):
    t, state = ui.t, ui.s["usb"]
    ready, busy = ui.s["state"] == "ready", state in USB_BUSY

    def leave(page):
        ui.call("usb", action="cancel", then=lambda _: ui.go(page))

    back = button(t["back"], lambda: leave("settings" if ui.maintenance else "network"),
                  "link", sensitive=not busy)
    action = None
    if not ready and state in (*_VERIFIED, "install", "blank", "update", "needsNetwork"):
        action = button(t["network"], lambda: leave("network"))
    elif state == "usbPermission":
        action = button(t["again"], lambda: ui.call("usb", action="cancel"), "primary")
    elif state in ("detected", "restored", "needsNetwork", "usbRetry"):
        key = "again" if state == "usbRetry" else "inspectUSB"
        action = button(t[key], lambda: ui.call("usb", action="inspect"), "primary")
    elif state in _WRITES:
        action = button(t[_WRITES[state]], lambda: _write(ui, state), "primary")
    elif state in _VERIFIED and not ui.maintenance:
        action = button(t["watchWiFiTitle"], lambda: ui.go("wifi"), "primary")
    verified = icon("emblem-ok-symbolic", 16) if ready and state in _VERIFIED else None
    return column(header(ui, 2),
                  card(row(icon("alarm-symbolic", 24), label("StopWatch", "heading"), verified,
                           spacer(), _elapsed(ui.usb_started) if busy else None), label(t[state], "muted")),
                  row(back, spacer(), action))


def _wifi(ui):
    t = ui.t
    return column(header(ui, 2),
                  card(row(icon("network-wireless-symbolic"), label(t["watchWiFiTitle"], "heading")),
                       label(t["watchWiFiGuide"])),
                  row(button(t["back"], lambda: ui.go("watch"), "link"), spacer(),
                      button(t["dotNext"], lambda: ui.go("dot"), "primary",
                             sensitive=ui.s["state"] == "ready" and ui.s["paired"])))


def view(ui):
    return {"network": _network, "watch": _watch, "wifi": _wifi}[ui.page](ui)

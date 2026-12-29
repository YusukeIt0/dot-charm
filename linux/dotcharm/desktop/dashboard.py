"""Connection, maintenance and recovery views for the shared session."""
from gi.repository import Gtk

from ..protocol import LANGUAGES
from .flow import UPDATES, busy
from .widgets import brand, button, card, column, icon, label, row, spacer

_NAMES = {"ja": "日本語", "en": "English", "ko": "한국어", "zh-Hant": "繁體中文",
          "zh-Hans": "简体中文", "fr": "Français", "de": "Deutsch", "it": "Italiano", "es": "Español"}


def _header(ui, status=None, settings=True):
    title = label("Dot charm", "title")
    title.set_line_wrap(False)
    subtitle = None
    if status:
        dot = label("●")
        dot.get_style_context().add_class("connected" if status == "connected" else "checking")
        subtitle = row(dot, label(ui.t[status], "muted", 22), gap=5)
    link = None
    if settings:
        link = Gtk.Button.new_from_icon_name("emblem-system-symbolic", Gtk.IconSize.LARGE_TOOLBAR)
        link.set_relief(Gtk.ReliefStyle.NONE)
        link.set_sensitive(not busy(ui.s))
        link.get_accessible().set_name(ui.t["settings"])
        link.set_tooltip_text(ui.t["settings"])
        link.set_valign(Gtk.Align.CENTER)
        link.connect("clicked", lambda *_: ui.go("settings"))
    return row(brand(ui), column(title, subtitle, gap=3), spacer(), link)


def _notice(ui, image, title, message, action, cancel=None, settings=False):
    return column(_header(ui, settings=settings),
                  card(row(icon(image), label(ui.t[title], "heading")), label(ui.t[message], "muted")),
                  row(cancel, spacer(), action))


def _offer(s):
    if (s["state"] == "ready" and s["dot"] == "confirmed" and s["watch"] == "recent"
            and s["watchUpdate"] in ("", "watchFailed", "watchOffline") and not busy(s)):
        return s["offer"]
    return 0


def _watch(ui, connected):
    s, t = ui.s, ui.t
    update, offer = s["watchUpdate"], _offer(s)

    def install():
        # A modal confirmation can outlive the offer it was opened for.
        if ui.page != "home" or _offer(ui.s) != offer:
            ui.error("expired")
            return
        ui.call("install-watch", offer=offer)

    def confirm():
        ui.confirm(t["watchConfirm"] + "\n\n" + t["watchInfo"], t["watchInstall"], install)

    status = update
    if not update and not offer:
        contact = {"recent": "watchSeen", "silent": "watchSilent", "unknown": "watchUnknown"}
        status = contact[s["watch"]] if connected else "checking"
    spinner = None
    if update in UPDATES:
        spinner = Gtk.Spinner()
        spinner.start()
    value = label(t[status], "muted", 23) if status else None
    action = button(t["watchRetry" if update else "watchInstall"], confirm, "primary") if offer else None
    line = row(icon("alarm-symbolic"), label("StopWatch"), spacer(), spinner, value,
               action if not update else None)
    if update and action:
        return column(line, row(spacer(), action), gap=5)
    return line


def _update_notice(ui):
    return ui.t["resumeUpdate" if ui.update_offer[0] == ui.version else "macAvailable"]


def _home(ui):
    s, t = ui.s, ui.t
    if s["state"] == "offline":
        return _notice(ui, "network-offline-symbolic", "offline", "autoRetry",
                       button(t["settings"], lambda: ui.go("settings"), "primary"))
    connected = s["state"] == "ready" and s["dot"] == "confirmed"
    checking = s["state"] in ("checking", "preparing") or s["dot"] in ("starting", "waiting")
    status = "connected" if connected else "checking" if checking else "notConnected"
    value = label(ui.version, "muted")
    if ui.can_manage and ui.update_offer:
        value = button(_update_notice(ui), lambda: ui.go("settings"), "link", sensitive=not busy(s))
    app = row(icon("computer-symbolic"), label(t["macApp"]), spacer(), value)
    return column(_header(ui, status), card(app, Gtk.Separator(), _watch(ui, connected), gap=16))


def _language(ui):
    selector = Gtk.ComboBoxText()
    for code in LANGUAGES:
        selector.append(code, _NAMES[code])
    selector.set_active_id(ui.s["language"])
    selector.set_sensitive(not busy(ui.s))
    selector.get_accessible().set_name(ui.t["language"])

    def changed(combo):
        code = combo.get_active_id()
        if code and code != ui.s["language"]:
            # Only a successful settings commit should change this selection.
            combo.set_active_id(ui.s["language"])
            ui.call("language", language=code)

    selector.connect("changed", changed)
    return row(icon("preferences-desktop-locale-symbolic"), label(ui.t["language"]), spacer(), selector)


def _sync(ui):
    ui.confirm(ui.t["syncFirst"], ui.t["syncPet"],
               lambda: ui.call("refresh-pet", then=lambda _: ui.go("pet")))


def _settings(ui):
    s, t = ui.s, ui.t

    def item(image, key, action, style="link", sensitive=True):
        control = button(t[key], action, style, sensitive=sensitive and not busy(s))
        control.get_child().set_justify(Gtk.Justification.LEFT)
        return row(icon(image), control)

    def pet():
        if ui.s["sync"] in ("checking", "waiting"):
            ui.go("pet")
        else:
            _sync(ui)

    header = row(button(t["back"], lambda: ui.go(ui.main_page()), "link"), spacer(),
                 label(t["settings"], "heading"), spacer())
    actions = []
    if ui.can_manage:
        checking = ui.checking_update
        update = item("software-update-available-symbolic", "checking" if checking else "macUpdate",
                      ui.update, sensitive=not checking)
        if ui.update_offer and not checking:
            update = row(update, spacer(), label(_update_notice(ui), "muted", 19))
        actions.append(update)
    if s["dot"] == "confirmed":
        actions.append(item("view-refresh-symbolic", "syncPet", pet))
    actions.append(item("alarm-symbolic", "watchSettings", ui.watch_setup))
    if s["state"] == "ready" and s["paired"]:
        actions.append(item("insert-link-symbolic", "dotSettings", lambda: ui.dot.edit(ui)))
    if s["stopped"]:
        toggle = item("media-playback-start-symbolic", "resume", lambda: ui.call("connect"))
    else:
        toggle = item("media-playback-pause-symbolic", "stop", lambda: ui.call("stop"))
    remove = None
    if ui.can_manage:
        remove = item("user-trash-symbolic", "uninstall", lambda: ui.go("uninstall"), "danger")
    return column(header, card(*actions, Gtk.Separator(), _language(ui), gap=7),
                  card(toggle, item("application-exit-symbolic", "quit", ui.quit), remove, gap=7))


def _pet(ui):
    sync, t = ui.s["sync"], ui.t
    back = button(t["back"], lambda: ui.go("settings"), "link")
    if sync == "checking":
        return _notice(ui, "view-refresh-symbolic", "syncChecking", "syncChanges", back)
    if sync == "waiting":
        return _notice(ui, "alarm-symbolic", "syncWaiting", "syncWiFi",
                       button(t["syncHome"], lambda: ui.go(ui.main_page()), "primary"),
                       button(t["syncPet"], lambda: _sync(ui), "link"))
    if sync == "failed":
        return _notice(ui, "dialog-warning-symbolic", "syncFailed", "syncKept",
                       button(t["again"], lambda: ui.call("refresh-pet"), "primary"), back)
    if sync == "done":
        return _notice(ui, "emblem-ok-symbolic", "syncDone", "syncApplied",
                       button(t["syncClose"], lambda: ui.go("settings"), "primary"))
    if sync == "same":
        return _notice(ui, "emblem-ok-symbolic", "syncSame", "syncMatches", back)
    return _settings(ui)


def view(ui):
    page, t = ui.page, ui.t
    if page == "home":
        return _home(ui)
    if page == "pet":
        return _pet(ui)
    if page == "welcome":
        return _notice(ui, "emblem-ok-symbolic", "welcome", "howToTalk",
                       button(t["begin"], lambda: ui.go(ui.main_page()), "primary"))
    if page == "stopped":
        return _notice(ui, "media-playback-pause-symbolic", "stopped", "manualOnly",
                       button(t["resume"], lambda: ui.call("connect"), "primary",
                              sensitive=not busy(ui.s)), settings=True)
    if page == "interrupted":
        saved = ui.s["saved"]
        return _notice(ui, "go-next-symbolic", "incomplete", "dotNextStep" if saved else "watchWiFiGuide",
                       button(t["continueSetup"], lambda: ui.go("dot" if saved else "wifi"), "primary"),
                       settings=True)
    if page == "uninstall" and ui.can_manage:
        return _notice(ui, "user-trash-symbolic", "removeTitle", "removeDetails",
                       button(t["uninstall"], ui.uninstall, "danger", sensitive=not busy(ui.s)),
                       button(t["cancel"], lambda: ui.go("settings"), "link"))
    return _settings(ui)

"""Dot setup. Only the service stores credentials or establishes consent."""
from gi.repository import Gdk, Gtk

from ..protocol import valid_id, valid_key
from .widgets import button, card, column, header, icon, label, row, spacer


PLATFORM = "https://platform.openai.com/settings/organization/"
PLUGINS = "https://chatgpt.com/plugins"


def _steps(text, second):
    start = 3 if second else 0
    lines = text.splitlines()[start:start + 3]
    return column(*(row(label(str(i), "accent", 2), label(line, width=35))
                    for i, line in enumerate(lines, 1)), gap=8)


def _page(ui, title, body, back, primary, *, link=None, other=None, help_key=None):
    symbol = {"dotIDHelp": "insert-link-symbolic", "dotKeyHelp": "dialog-password-symbolic"}
    heading = row(icon(symbol.get(help_key, "mail-message-new-symbolic")),
                  label(ui.t[title], "heading", 18), spacer(), link)
    return column(header(ui, 3, help_key), card(heading, body),
                  row(button(ui.t["back"], back, "link") if back else None,
                      spacer(), other, primary))


def _paste(receive):
    clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
    if clipboard:
        clipboard.request_text(lambda _, text, *_args: receive(text))
    else:
        receive(None)


class DotForm:
    def __init__(self):
        self.buffer = Gtk.EntryBuffer()
        self.reset()

    def reset(self):
        self.buffer.set_text("", -1)
        self.tunnel = ""
        self.field = None
        self.guide = "start"
        self.origin = "wifi"
        self.replacing = False
        self.status = None
        self.request_back = "start"
        self.copied = self.recopied = False
        self.revision = object()

    @property
    def editing(self):
        return self.field is not None

    def _show(self, ui, guide):
        if guide == "request":
            self.request_back = self.guide
        self.guide = guide
        self.revision = object()
        ui.redraw()

    def edit(self, ui, origin="settings", key_only=False):
        self.reset()
        self.origin = origin
        self.replacing = ui.s["saved"]
        self.field = "id"
        ui.go("dot")
        if not self.replacing:
            return
        revision = self.revision

        def loaded(reply):
            if revision is not self.revision:
                return
            tunnel = reply.get("tunnelID")
            if not valid_id(tunnel):
                ui.error("dotReadError")
            elif key_only:
                self.tunnel = tunnel
                self.field = "key"
                self._show(ui, "start")
            else:
                self.buffer.set_text(tunnel, -1)
                self._show(ui, "manual")

        # A missing keyring item can be repaired by entering both values.
        ui.call("dot-id", then=loaded)

    def _back(self, ui):
        self.buffer.set_text("", -1)
        if self.guide != "start":
            self._show(ui, "first" if self.guide == "second" else "start")
        elif self.field == "key":
            self.field = "id"
            self.buffer.set_text(self.tunnel, -1)
            self._show(ui, "manual")
        else:
            origin = self.origin
            self.reset()
            if ui.s["state"] != "ready":
                ui.go("network")
            elif origin == "dot":
                ui.redraw()
            else:
                ui.go(origin)

    def _input(self, ui, value, advance):
        value = (value or "").strip()
        tunnel = self.field == "id"
        if not (valid_id(value) if tunnel else valid_key(value)):
            ui.error("dotBadID" if tunnel else "dotBadKey")
        elif not advance:
            self.buffer.set_text(value, -1)
        elif tunnel:
            self.tunnel = value
            self.field = "key"
            self.buffer.set_text("", -1)
            self._show(ui, "start")
        else:
            self.buffer.set_text(value, -1)
            if self.guide != "manual":
                self._show(ui, "manual")
            revision = self.revision

            def saved(reply):
                if self.revision is revision:
                    self.reset()
                    ui.go("dot" if reply["state"] == "ready" else "network")

            def save():
                if self.revision is revision:
                    ui.call("dot-save", then=saved, replacing=self.replacing,
                            pair={"tunnelID": self.tunnel, "apiKey": value})

            if self.replacing:
                ui.confirm(ui.t["replaceSaved"], ui.t["dotSave"], save)
            else:
                save()

    def _entry(self, ui):
        t, tunnel = ui.t, self.field == "id"
        title = "idTitle" if tunnel else "keyTitle"
        key = "dotID" if tunnel else "dotKey"

        def open_page():
            if ui.open(PLATFORM + ("tunnels" if tunnel else "api-keys")):
                self._show(ui, "first")
            else:
                ui.error("dotPageError")

        def paste(advance):
            revision = self.revision

            def receive(text):
                if self.revision is revision:
                    self._input(ui, text, advance)

            _paste(receive)

        if self.guide == "start":
            link = button(t["ownID" if tunnel else "ownKey"], lambda: self._show(ui, "manual"), "link")
            body = label(t["idIntro" if tunnel else "keyIntro"])
            primary = button(t["dotPlatform"], open_page, "primary")
            return _page(ui, title, body, lambda: self._back(ui), primary, link=link, help_key=key + "Help")
        link = button(t["dotPlatform"], open_page, "link")
        if self.guide == "manual":
            entry = Gtk.Entry(buffer=self.buffer, visibility=False, hexpand=True,
                              placeholder_text=t[key], input_purpose=Gtk.InputPurpose.PASSWORD)
            entry.get_accessible().set_name(t[key])
            body = row(entry, button(t["dotPaste"], lambda: paste(False)))
            primary = button(t["dotNext" if tunnel else "dotSave"],
                             lambda: self._input(ui, self.buffer.get_text(), True),
                             "primary", bool(self.buffer.get_length()))

            def changed(field):
                # Ignore clipboard text returned after the user typed a new draft.
                self.revision = object()
                primary.set_sensitive(bool(field.get_text_length()))

            entry.connect("changed", changed)
            entry.connect("activate", lambda e: primary.clicked() if primary.get_sensitive() else None)
        else:
            second = self.guide == "second"
            if second:
                title = "chooseAccess"
            body = _steps(t[key + "Guide"], second)
            if not tunnel and not second:
                primary = button(t["dotNext"], lambda: self._show(ui, "second"), "primary")
            else:
                primary = button(t["pasteID" if tunnel else "pasteKey"], lambda: paste(True), "primary")
        return _page(ui, title, body, lambda: self._back(ui), primary, link=link, help_key=key + "Help")

    def _copy_id(self, ui, opening):
        revision = self.revision

        def loaded(reply):
            if self.revision is not revision or reply["dot"] != "plugin":
                return
            tunnel = reply.get("tunnelID")
            if not valid_id(tunnel) or not ui.copy(tunnel):
                ui.error("dotCopyError")
            elif opening:
                if ui.open(PLUGINS):
                    self.recopied = False
                    self._show(ui, "first")
                else:
                    ui.error("dotFailed")
            else:
                self.recopied = True
                ui.redraw()

        ui.call("dot-id", then=loaded)

    def _plugin(self, ui):
        t = ui.t
        other = None
        if self.guide == "start":
            link = button(t["dotAdded"], lambda: self._show(ui, "request"), "link")
            body = label(t["pluginIntro"])
            primary = button(t["dotCopyOpen"], lambda: self._copy_id(ui, True), "primary")
        else:
            second = self.guide == "second"
            link = button(t["dotCopied" if self.recopied else "dotRecopy"],
                          lambda: self._copy_id(ui, False), "link")
            body = _steps(t["dotPlugin"], second)
            other = button(t["dotOpen"], lambda: ui.open(PLUGINS) or ui.error("dotFailed"), "link")
            primary = button(t["dotNext"], lambda: self._show(ui, "request" if second else "second"),
                             "primary")

        def back():
            if self.guide == "start":
                ui.call("dot-cancel")
            else:
                self._show(ui, "first" if self.guide == "second" else "start")

        return _page(ui, "dotSettings", body, back, primary, link=link, other=other)

    def _request(self, ui):
        t, voice = ui.t, self.status == "enableVoice"

        def copy():
            self.copied = ui.copy(t["dotPrompt"])
            if not self.copied:
                ui.error("dotFailed")
            ui.redraw()

        def back():
            if voice:
                ui.call("dot-cancel")
            else:
                self.copied = False
                self._show(ui, self.request_back)

        if voice and self.copied:
            primary = button(t["nextDot"], lambda: ui.call("dot-connect"), "primary")
        else:
            primary = button(t["dotCopied" if self.copied else "dotCopy"], copy, "primary")
        return _page(ui, "dotSettings", label(t["enableVoice" if voice else "dotRequest"]), back, primary)

    def view(self, ui):
        s, t = ui.s, ui.t
        if not s["saved"] and not self.editing:
            self.field = "id"
        if self.editing:
            return self._entry(ui)
        if self.status != s["dot"]:
            self.status = s["dot"]
            self.revision = object()
            self.guide = "request" if self.status == "plugin" and s["autoDot"] else "start"
            self.request_back = "start"
            self.copied = self.recopied = False
        if self.status == "enableVoice" or self.guide == "request":
            return self._request(ui)
        if self.status == "plugin":
            return self._plugin(ui)

        def leave():
            if ui.s["state"] != "ready":
                ui.go("network")
            else:
                ui.go("home" if ui.s["autoDot"] else "wifi")

        def cancelled(reply):
            # A confirmation can win the race. Keep the resulting welcome page.
            if reply["dot"] == "idle":
                leave()

        back, other = leave, None
        if self.status in ("starting", "waiting"):
            spinner = Gtk.Spinner()
            spinner.start()
            body = row(spinner, label(t["dotStarting" if self.status == "starting" else "dotWaiting"]))
            back = None
            primary = button(t["cancel"], lambda: ui.call("dot-cancel", then=cancelled))
        elif self.status == "confirmed":
            message = {"waiting": "petWaiting", "delivered": "petDone"}.get(s["pet"], "dotConfirmed")
            body = label(t[message])
            if s["pet"] != "delivered":
                wifi = Gtk.Expander(label=t["watchWiFiTitle"])
                wifi.add(label(t["watchWiFiGuide"]))
                body = column(body, wifi)
            primary = button(t["begin"], lambda: ui.go("home"), "primary")
        elif self.status == "keyRejected":
            body = label(t["keyRejected"], "error")
            primary = button(t["replaceKey"], lambda: self.edit(ui, "dot", key_only=True), "primary")
        else:
            failed = self.status == "failed"
            body = label(t["dotFailed"], "error") if failed else label(t["dotSaved"])
            other = button(t["dotEdit"], lambda: self.edit(ui, "dot"), "link")
            primary = button(t["again" if failed else "nextDot"], lambda: ui.call("dot-connect"), "primary")
        return _page(ui, "dotSettings", body, back, primary, other=other)

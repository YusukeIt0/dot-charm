"""Exercise the real GTK controls with a simulated local service and clipboard."""
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from dotcharm.i18n import catalog
from dotcharm.paths import Layout

try:
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gtk
except (ImportError, ValueError):
    Gtk = None


TUNNEL = "tunnel_" + "x" * 20
KEY = "sk-" + "y" * 24


def children(widget):
    yield widget
    if isinstance(widget, Gtk.Container):
        for child in widget.get_children():
            yield from children(child)


@unittest.skipUnless(Gtk and Gtk.init_check([])[0], "needs GTK 3 and a display")
class DotSetup(unittest.TestCase):
    def setUp(self):
        from dotcharm.desktop.dot import DotForm
        root = Path(__file__).resolve().parents[1]
        self.client = SimpleNamespace(layout=Layout(root, root, root))
        self.s = dict(state="ready", saved=False, autoDot=False, dot="idle", pet="")
        self.t = catalog(self.client.layout, "en")
        self.open, self.copy = Mock(return_value=True), Mock(return_value=True)
        self.error, self.call, self.confirm = Mock(), Mock(), Mock()
        self.go, self.redraw = Mock(), Mock()
        self.form = DotForm()
        self.addCleanup(self.form.reset)

    def control(self, key=None):
        view = self.form.view(self)
        self.addCleanup(view.destroy)
        for widget in children(view):
            if key is None and isinstance(widget, Gtk.Entry):
                return widget
            if key and isinstance(widget, Gtk.Button) and widget.get_label() == self.t[key]:
                return widget
        self.fail(f"Missing control {key}")

    def click(self, key):
        button = self.control(key)
        self.assertTrue(button.get_sensitive())
        button.clicked()

    def reply(self, op, **extra):
        args, kwargs = self.call.call_args
        self.assertEqual(args, (op,))
        kwargs["then"](dict(self.s, **extra))

    def test_manual_validation_and_redraw(self):
        self.click("ownID")
        self.assertTrue(self.form.editing)
        self.assertFalse(self.control("dotNext").get_sensitive())
        self.control().set_text(KEY)
        self.click("dotNext")
        self.error.assert_called_once_with("dotBadID")
        self.control().set_text(TUNNEL)
        self.click("dotNext")
        self.click("ownKey")
        entry = self.control()
        self.assertFalse(entry.get_visibility())
        self.assertEqual(entry.get_text(), "")
        entry.set_text("sk-admin-" + "x" * 24)
        self.click("dotSave")
        self.error.assert_called_with("dotBadKey")
        self.call.assert_not_called()
        entry.set_text(KEY)
        self.s["state"] = "offline"
        self.assertEqual(self.control().get_text(), KEY)
        self.click("dotSave")
        self.assertEqual(self.call.call_args.kwargs["pair"], dict(tunnelID=TUNNEL, apiKey=KEY))
        self.assertFalse(self.call.call_args.kwargs["replacing"])
        self.confirm.assert_not_called()
        self.reply("dot-save", saved=True)
        self.assertFalse(self.form.editing)
        self.assertEqual(entry.get_text(), "")
        self.go.assert_called_with("network")
        self.copy.assert_not_called()

    def test_guided_setup_and_retry(self):
        self.open.return_value = False
        self.click("dotPlatform")
        self.error.assert_called_with("dotPageError")
        self.open.return_value = True
        self.click("dotPlatform")
        self.assertTrue(self.open.call_args.args[0].endswith("/tunnels"))
        with patch("dotcharm.desktop.dot._paste", lambda receive: receive(TUNNEL)):
            self.click("pasteID")
        self.click("dotPlatform")
        self.assertTrue(self.open.call_args.args[0].endswith("/api-keys"))
        self.click("dotNext")
        self.click("back")
        self.click("dotNext")
        with patch("dotcharm.desktop.dot._paste", lambda receive: receive(" " + KEY + "\n")):
            self.click("pasteKey")
        self.assertEqual(self.control().get_text(), KEY)
        self.reply("dot-save", saved=True, dot="starting")
        self.go.assert_called_with("dot")
        self.assertEqual(self.call.call_count, 1)
        self.copy.assert_not_called()

    def test_replace_key_needs_confirmation(self):
        self.s.update(saved=True, dot="keyRejected")
        self.click("replaceKey")
        self.reply("dot-id", tunnelID=TUNNEL)
        self.click("ownKey")
        with patch("dotcharm.desktop.dot._paste", lambda receive: receive(KEY)):
            self.click("dotPaste")
        self.click("dotSave")
        self.confirm.assert_called_once()
        self.assertEqual(self.call.call_count, 1)
        self.confirm.call_args.args[-1]()
        self.assertTrue(self.call.call_args.kwargs["replacing"])
        self.assertEqual(self.call.call_args.kwargs["pair"], dict(tunnelID=TUNNEL, apiKey=KEY))
        self.copy.assert_not_called()

    def test_settings_back_and_late_results(self):
        self.s.update(saved=True, autoDot=True, dot="confirmed")
        self.form.edit(self)
        self.reply("dot-id", tunnelID=TUNNEL)
        self.assertFalse(self.control().get_visibility())
        self.assertEqual(self.control().get_text(), TUNNEL)
        self.click("dotNext")
        self.click("back")
        self.assertEqual(self.control().get_text(), TUNNEL)
        self.click("back")
        self.click("back")
        self.go.assert_called_with("settings")
        self.form.edit(self)
        self.form.reset()
        self.reply("dot-id", tunnelID=TUNNEL)
        self.assertFalse(self.form.editing)
        self.assertEqual(self.form.buffer.get_length(), 0)

    def test_plugin_copy_id_only_then_request(self):
        self.s.update(saved=True, dot="plugin")
        self.click("dotCopyOpen")
        self.reply("dot-id", tunnelID=KEY)
        self.copy.assert_not_called()
        self.open.assert_not_called()
        self.click("dotCopyOpen")
        self.reply("dot-id", tunnelID=TUNNEL)
        self.copy.assert_called_once_with(TUNNEL)
        self.open.assert_called_once_with("https://chatgpt.com/plugins")
        self.click("dotNext")
        self.click("back")
        self.click("dotNext")
        self.click("dotNext")
        self.click("dotCopy")
        self.copy.assert_called_with(self.t["dotPrompt"])
        self.control("dotCopied")
        self.click("back")
        self.control("dotRecopy")
        self.click("back")
        self.click("back")
        self.click("dotAdded")
        self.control("dotCopy")

    def test_resubscribe_and_voice_reconnect(self):
        self.s.update(saved=True, autoDot=True, dot="plugin")
        self.click("dotCopy")
        self.open.assert_not_called()
        self.call.assert_not_called()
        self.s["dot"] = "waiting"
        self.control("cancel")
        self.s["dot"] = "enableVoice"
        self.copy.return_value = False
        self.click("dotCopy")
        self.copy.return_value = True
        self.click("dotCopy")
        self.call.assert_not_called()
        self.click("nextDot")
        self.call.assert_called_once_with("dot-connect")

    def test_cancel_and_late_paste(self):
        self.click("dotPlatform")
        with patch("dotcharm.desktop.dot._paste") as clipboard:
            self.click("pasteID")
        self.form.reset()
        clipboard.call_args.args[0](TUNNEL)
        self.assertFalse(self.form.editing)
        self.s.update(saved=True, dot="waiting")
        self.click("cancel")
        self.reply("dot-cancel", dot="confirmed")
        self.go.assert_not_called()
        self.click("cancel")
        self.reply("dot-cancel", dot="idle")
        self.go.assert_called_with("wifi")

    def test_paste_does_not_overwrite_new_input(self):
        self.click("ownID")
        with patch("dotcharm.desktop.dot._paste") as clipboard:
            self.click("dotPaste")
        self.control().set_text("draft")
        clipboard.call_args.args[0](TUNNEL)
        self.assertEqual(self.control().get_text(), "draft")

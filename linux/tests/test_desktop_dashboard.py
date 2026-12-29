"""Exercise the real GTK controls with a local, inert session snapshot."""
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

from dotcharm.i18n import catalog
from dotcharm.paths import Layout
from dotcharm.protocol import LANGUAGES

try:
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gtk
except (ImportError, ValueError):
    Gtk = None


def children(widget):
    yield widget
    if isinstance(widget, Gtk.Container):
        for child in widget.get_children():
            yield from children(child)


@unittest.skipUnless(Gtk and Gtk.init_check()[0], "GTK 3 and a display required")
class Dashboard(unittest.TestCase):
    def setUp(self):
        root = Path(__file__).resolve().parents[1]
        layout = Layout(root, root, root)
        self.s = dict(state="ready", dot="confirmed", stopped=False, language="en", paired=True,
                      saved=True, watch="recent", offer=0, watchUpdate="", sync="confirm", usb="unplugged")
        self.ui = SimpleNamespace(client=SimpleNamespace(layout=layout), version="1.2.3",
                                  s=self.s, t=catalog(layout, "en"), can_manage=False,
                                  checking_update=False, update_offer=None,
                                  go=Mock(), call=Mock(), confirm=Mock(), error=Mock(), quit=Mock(),
                                  main_page=Mock(return_value="home"), watch_setup=Mock(),
                                  dot=Mock(), update=Mock(), uninstall=Mock())

    def render(self, page):
        from dotcharm.desktop import dashboard
        self.ui.page = page
        view = dashboard.view(self.ui)
        self.addCleanup(view.destroy)
        self.widgets = list(children(view))
        self.labels = {w.get_text() for w in self.widgets if isinstance(w, Gtk.Label)}
        self.buttons = {w.get_label() or w.get_accessible().get_name(): w
                        for w in self.widgets if isinstance(w, Gtk.Button)}

    def click(self, key):
        control = self.buttons[self.ui.t[key]]
        self.assertTrue(control.get_sensitive())
        control.clicked()

    def test_ui_does_not_start_updates_and_checks_the_confirmed_offer(self):
        self.s["offer"] = 11
        self.render("home")
        self.assertIn(self.ui.version, self.labels)
        self.assertIn(self.ui.t["connected"], self.labels)
        self.click("watchInstall")
        self.ui.call.assert_not_called()
        self.s["offer"] = 12
        self.ui.confirm.call_args.args[2]()
        self.ui.error.assert_called_once_with("expired")
        self.ui.call.assert_not_called()
        self.s["watchUpdate"] = "watchFailed"
        self.render("home")
        self.click("watchRetry")
        self.ui.confirm.call_args.args[2]()
        self.ui.call.assert_called_once_with("install-watch", offer=12)

    def test_watch_contact_and_progress(self):
        for changes, expected in ((dict(watch="silent"), "watchSilent"),
                                  (dict(watch="recent", dot="waiting"), "checking"),
                                  (dict(dot="confirmed", watchUpdate="watchUpdating"), "watchUpdating"),
                                  (dict(state="offline"), "autoRetry")):
            self.s.update(changes, offer=9)
            self.render("home")
            self.assertIn(self.ui.t[expected], self.labels)
            self.assertNotIn(self.ui.t["watchInstall"], self.buttons)
            self.assertNotIn(self.ui.t["watchRetry"], self.buttons)
        self.click("settings")
        self.ui.go.assert_called_once_with("settings")

    def test_settings_and_language_switch_are_explicit(self):
        for code in LANGUAGES:
            self.s["language"] = code
            self.ui.t = catalog(self.ui.client.layout, code)
            self.render("settings")
            self.assertIn(self.ui.t["language"], self.labels)
            selector = next(w for w in self.widgets if isinstance(w, Gtk.ComboBoxText))
            self.assertEqual(selector.get_active_id(), code)
            self.assertEqual(len(selector.get_model()), len(LANGUAGES))
            self.assertNotIn(self.ui.t["macUpdate"], self.buttons)
            self.assertNotIn(self.ui.t["uninstall"], self.buttons)
        self.ui.call.assert_not_called()
        selector.set_active_id("ja")
        self.ui.call.assert_called_once_with("language", language="ja")
        self.assertEqual(selector.get_active_id(), self.s["language"])
        self.click("watchSettings")
        self.ui.watch_setup.assert_called_once_with()
        self.click("dotSettings")
        self.ui.dot.edit.assert_called_once_with(self.ui)
        self.click("stop")
        self.assertEqual(self.ui.call.call_args.args, ("stop",))

    def test_removal_requires_management_and_confirmation(self):
        self.render("uninstall")
        self.assertNotIn(self.ui.t["uninstall"], self.buttons)
        self.ui.can_manage = True
        self.render("settings")
        self.click("macUpdate")
        self.ui.update.assert_called_once_with()
        self.click("uninstall")
        self.ui.go.assert_called_once_with("uninstall")
        self.ui.uninstall.assert_not_called()
        self.render("uninstall")
        self.click("uninstall")
        self.ui.uninstall.assert_called_once_with()

    def test_app_update_notice_and_manual_check_in_each_language(self):
        self.ui.can_manage = True
        self.render("home")
        self.assertNotIn(self.ui.t["macAvailable"], self.buttons)
        self.ui.update_offer = ("1.2.4", "a" * 64)
        for code in LANGUAGES:
            self.ui.t = catalog(self.ui.client.layout, code)
            self.render("home")
            self.click("macAvailable")
            self.ui.go.assert_called_with("settings")
            self.render("settings")
            self.assertIn(self.ui.t["macAvailable"], self.labels)
            self.click("macUpdate")
        self.assertEqual(self.ui.update.call_count, len(LANGUAGES))
        self.ui.checking_update = True
        self.render("settings")
        self.assertFalse(self.buttons[self.ui.t["checking"]].get_sensitive())

    def test_recovery_does_not_advertise_a_new_version(self):
        self.ui.can_manage = True
        self.ui.update_offer = (self.ui.version, "a" * 64)
        for code in LANGUAGES:
            self.ui.t = catalog(self.ui.client.layout, code)
            self.render("home")
            self.assertNotIn(self.ui.t["macAvailable"], self.buttons)
            self.click("resumeUpdate")
            self.ui.go.assert_called_with("settings")
            self.render("settings")
            self.assertIn(self.ui.t["resumeUpdate"], self.labels)
        self.ui.update.assert_not_called()

    def test_return_to_setup_or_resume(self):
        self.render("welcome")
        self.click("begin")
        self.ui.go.assert_called_once_with("home")
        for saved, target in ((False, "wifi"), (True, "dot")):
            self.s.update(dot="idle", saved=saved)
            self.render("interrupted")
            self.click("continueSetup")
            self.ui.go.assert_called_with(target)
        self.s.update(state="idle", stopped=True)
        self.render("settings")
        self.assertNotIn(self.ui.t["syncPet"], self.buttons)
        self.assertNotIn(self.ui.t["dotSettings"], self.buttons)
        self.render("stopped")
        self.click("resume")
        self.assertEqual(self.ui.call.call_args.args, ("connect",))

    def test_pet_asks_before_refresh_and_can_reopen_pending_progress(self):
        self.render("settings")
        self.click("syncPet")
        self.ui.call.assert_not_called()
        self.ui.confirm.call_args.args[2]()
        self.assertEqual(self.ui.call.call_args.args, ("refresh-pet",))
        self.s["sync"] = "checking"
        self.ui.call.call_args.kwargs["then"](self.s)
        self.ui.go.assert_called_once_with("pet")
        self.render("settings")
        self.click("syncPet")
        self.assertEqual(self.ui.go.call_count, 2)
        for state in ("checking", "waiting", "done", "same", "failed"):
            self.s["sync"] = state
            self.render("pet")
            self.assertIn(self.ui.t["sync" + state.capitalize()], self.labels)
        self.assertEqual(self.ui.call.call_count, 1)

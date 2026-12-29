"""Click through the setup views without starting a browser or USB helper."""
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


def descendants(widget):
    yield widget
    if isinstance(widget, Gtk.Container):
        for child in widget.get_children():
            yield from descendants(child)


@unittest.skipUnless(Gtk and Gtk.init_check([])[0], "GTK 3 and a display required")
class DesktopSetup(unittest.TestCase):
    def setUp(self):
        root = Path(__file__).resolve().parents[1]
        layout = Layout(root, root, root)
        self.ui = SimpleNamespace(
            client=SimpleNamespace(layout=layout), t=catalog(layout, "en"),
            s=dict(state="ready", percent=34, usb="detected", paired=False, saved=False),
            maintenance=False, registering=False, waiting_browser=False, login_pending=False, usb_started=0,
            go=Mock(), call=Mock(), open=Mock(return_value=True), redraw=Mock(), error=Mock(),
            confirm=Mock(), help=Mock(), _schedule_poll=Mock())

    def render(self, page="network", **state):
        from dotcharm.desktop import setup
        self.ui.page = page
        self.ui.s.update(state)
        widget = setup.view(self.ui)
        self.addCleanup(widget.destroy)
        self.children = list(descendants(widget))
        self.buttons = {w.get_label(): w for w in self.children if isinstance(w, Gtk.Button)}

    def click(self, key):
        button = self.buttons[self.ui.t[key]]
        self.assertTrue(button.get_sensitive())
        button.clicked()

    def test_account_creation_is_separate_from_sign_in(self):
        self.render(state="idle")
        self.click("registerNew")
        self.ui.open.assert_called_once_with("https://login.tailscale.com/start")
        self.assertTrue(self.ui.registering)
        self.ui.call.assert_not_called()
        self.render()
        self.click("loginService")
        self.assertTrue(self.ui.login_pending)
        self.ui.call.assert_called_once_with("connect")

    def test_browser_step_and_refresh(self):
        for state, key in (("permission", "allow"), ("signin", "browser"),
                           ("approval", "machines"), ("signature", "machines")):
            with self.subTest(state=state):
                self.render(state=state)
                help_button = next(w for w in self.buttons.values()
                                   if w.get_tooltip_text() == self.ui.t["help"])
                help_button.clicked()
                self.ui.help.assert_called_with("startHelp" if state == "signin" else state + "Help")
                self.click(key)
                self.assertEqual(self.ui.call.call_args.args, ("login",))
                link = ("https://console.tailscale.com/admin/machines" if key == "machines"
                        else "https://login.tailscale.com/example")
                self.ui.call.call_args.kwargs["then"](dict(state=state, link=link))
                self.ui.open.assert_called_with(link)
                self.render()
                self.click("refresh")
                self.ui.call.assert_called_with("refresh")
                self.assertFalse(self.ui.waiting_browser)

    def test_network_progress_cancel_and_continue(self):
        self.render(state="preparing")
        progress = next(w for w in self.children if isinstance(w, Gtk.ProgressBar))
        self.assertAlmostEqual(progress.get_fraction(), 0.34)
        self.click("cancel")
        self.ui.call.assert_called_once_with("cancel")
        self.render(state="ready")
        self.click("nextUSB")
        self.ui.go.assert_called_once_with("watch")

    def test_writes_require_confirmation_and_the_same_state(self):
        self.render("watch")
        self.click("inspectUSB")
        self.ui.call.assert_called_once_with("usb", action="inspect")
        for action, key in (("install", "installUSB"), ("blank", "installUSB"),
                            ("update", "updateUSB"), ("recover", "restoreUSB")):
            with self.subTest(action=action):
                self.ui.call.reset_mock()
                self.render("watch", usb=action, state="offline" if action == "recover" else "ready")
                self.click(key)
                self.ui.call.assert_not_called()
                self.ui.confirm.call_args.args[2]()
                self.ui.call.assert_called_once_with("usb", action=action)
        self.render("watch", state="ready", usb="update")
        self.click("updateUSB")
        self.ui.call.reset_mock()
        self.ui.s["usb"] = "unplugged"
        self.ui.confirm.call_args.args[2]()
        self.ui.call.assert_not_called()

    def test_retry_permission_resets_selection_for_detection(self):
        self.render("watch", usb="usbPermission")
        self.click("again")
        self.ui.call.assert_called_once_with("usb", action="cancel")
        self.render("watch", usb="detected")
        self.click("inspectUSB")
        self.ui.call.assert_called_with("usb", action="inspect")

    def test_recovery_messages(self):
        from dotcharm.desktop.controller import Controller
        self.ui.window = Mock()
        self.ui._message = lambda code: Controller._message(self.ui, code)
        for code, key in (("settings", "settingsError"), ("confirm", "confirmAgain"),
                          ("permission", "accessDenied")):
            Controller.error(self.ui, code)
            self.ui.window.message.assert_called_with(self.ui.t[key])

    def test_failed_save_does_not_announce_success(self):
        from dotcharm.desktop.controller import Controller
        ui = self.ui
        ui.page, ui.dot, ui.tray = "dot", Mock(editing=False), Mock()
        ui.window, ui._navigate = Mock(), Mock()
        ui._message = lambda code: Controller._message(ui, code)
        ui.s.update(language="en", stopped=False, watchUpdate="", autoDot=False,
                    dot="waiting", paired=True, error="")
        Controller._accept(ui, dict(ui.s, dot="confirmed", error="settings"))
        ui.window.report.assert_called_once_with(ui.t["settingsError"])
        ui._navigate.assert_called_once_with("home")
        Controller._accept(ui, dict(ui.s, error="", autoDot=True))
        ui.window.report.assert_called_with("")

    def test_busy_detection_follows_other_clients_progress(self):
        from dotcharm.desktop.controller import Controller
        from dotcharm.protocol import Error
        ui = self.ui
        ui.closed = ui.pending = False
        ui.page, ui.dot, ui.tray = "watch", Mock(editing=False), Mock()
        ui._submit = Mock()
        ui.s.update(language="en", stopped=False, watchUpdate="")
        task = Mock()
        task.result.side_effect = Error("busy")
        Controller._finish(ui, task, "usb", None, True)
        ui._submit.assert_called_once_with("status", None, {}, poll=True)
        ui._accept = lambda s: Controller._accept(ui, s)
        task.result.side_effect = None
        task.result.return_value = dict(ui.s, usb="writing")
        Controller._finish(ui, task, "status", None, True)
        self.assertEqual(ui.s["usb"], "writing")
        ui.redraw.assert_called_once()

    def test_tray_quit_after_a_failed_poll(self):
        from dotcharm.desktop.controller import Controller
        from dotcharm.desktop.tray import Tray
        from dotcharm.protocol import Error
        ui = self.ui
        ui.s.update(language="en", stopped=False, autoDot=True, dot="confirmed", watchUpdate="")
        ui.closed = ui.pending = False
        ui.window, ui.show, ui.dot, ui.close = Mock(), Mock(), Mock(), Mock()
        ui.quit = lambda: Controller.quit(ui)
        tray = SimpleNamespace(ui=ui, signature=None, menu=Gtk.Menu())
        self.addCleanup(tray.menu.destroy)
        Tray.refresh(tray)
        task = Mock()
        task.result.side_effect = Error("service")
        Controller._finish(ui, task, "status", None, True)
        self.assertFalse(ui.s)
        tray.menu.get_children()[-1].activate()
        ui.close.assert_called_once()

    def test_usb_clock_survives_an_unrelated_update(self):
        from dotcharm.desktop.controller import Controller
        ui = self.ui
        ui.page, ui.dot, ui.tray = "watch", Mock(editing=False), Mock()
        ui.s.update(language="en", stopped=False, watchUpdate="")
        with patch("dotcharm.desktop.controller.monotonic", side_effect=[10, 85]):
            Controller._accept(ui, dict(ui.s, usb="writing"))
            Controller._accept(ui, dict(ui.s, state="offline"))
        with patch("dotcharm.desktop.setup.monotonic", return_value=85):
            self.render("watch")
            self.assertTrue(any(isinstance(w, Gtk.Label) and w.get_text() == "1:15" for w in self.children))

    def test_busy_offline_and_maintenance(self):
        for state in ("inspecting", "writing", "restoring"):
            self.render("watch", usb=state)
            self.assertFalse(self.buttons[self.ui.t["back"]].get_sensitive())
            self.assertTrue(any(isinstance(w, Gtk.Spinner) for w in self.children))
        self.render("watch", state="offline", usb="install")
        self.assertNotIn(self.ui.t["installUSB"], self.buttons)
        self.click("network")
        self.ui.call.call_args.kwargs["then"]({})
        self.ui.go.assert_called_with("network")
        self.ui.maintenance = True
        self.render("watch", state="ready", usb="installed")
        self.assertNotIn(self.ui.t["watchWiFiTitle"], self.buttons)
        self.click("back")
        self.assertEqual(self.ui.call.call_args.kwargs["action"], "cancel")
        self.ui.call.call_args.kwargs["then"]({})
        self.ui.go.assert_called_with("settings")

    def test_wifi_guide_and_dot(self):
        self.render("watch", usb="current", paired=True)
        self.click("watchWiFiTitle")
        self.ui.go.assert_called_with("wifi")
        self.render("wifi")
        self.assertIn(self.ui.t["watchWiFiGuide"],
                      [w.get_text() for w in self.children if isinstance(w, Gtk.Label)])
        self.click("back")
        self.ui.go.assert_called_with("watch")
        self.click("dotNext")
        self.ui.go.assert_called_with("dot")

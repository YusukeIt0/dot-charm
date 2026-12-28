"""Exercise maintenance with a real worker and a controlled UI event queue."""
from pathlib import Path
from queue import Queue
from threading import get_ident
import unittest
from unittest.mock import Mock, patch

from dotcharm.paths import Layout
from dotcharm.protocol import Error

try:
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("AyatanaAppIndicator3", "0.1")
except (ImportError, ValueError):
    gi = None


@unittest.skipUnless(gi, "GTK and AppIndicator bindings required")
class Maintenance(unittest.TestCase):
    def setUp(self):
        from dotcharm.desktop import controller
        root = Path(__file__).resolve().parents[1]
        self.client = Mock(layout=Layout(root, root, root))
        self.client.can_manage.return_value = True
        self.client.request.return_value = {}
        self.queue = Queue()
        loop = Mock(idle_add=lambda *args: self.queue.put(args))
        patches = patch.multiple(controller, GLib=loop, Window=Mock(), Tray=Mock(),
                                 DotForm=Mock(), label=Mock())
        patches.start()
        self.addCleanup(patches.stop)
        self.ui = controller.Controller(Mock(), self.client)
        self.addCleanup(self.ui.worker.shutdown)
        self.ui.s = dict(usb="unplugged", watchUpdate="")
        self.ui.page = "settings"
        self.ui.redraw = Mock()
        self.ui._accept = Mock()
        self.ui.window.message.return_value = True

    def dispatch(self):
        callback, *args = self.queue.get(timeout=3)
        self.assertFalse(callback(*args))

    def test_requires_permission_and_fresh_confirmation(self):
        ui = self.ui
        self.assertTrue(ui.can_manage)
        ui.can_manage = False
        ui.update()
        ui.window.message.assert_not_called()
        ui.can_manage = True
        ui.window.message.return_value = False
        ui.update()
        ui.window.message.assert_called_once_with(ui.t["macConfirm"] + "\n\n" + ui.t["macKeep"],
                                                  ui.t["macRestart"], ui.t["cancel"])
        ui.uninstall()  # Not on the removal page.
        ui.confirm = Mock()
        ui.update()
        ui.s["usb"] = "writing"
        ui.confirm.call_args.args[2]()
        self.assertFalse(ui.pending)
        self.client.maintain.assert_not_called()

    def test_update_serializes_with_poll_and_blocks_other_requests(self):
        ui = self.ui
        workers = []

        def update(action):
            workers.append(get_ident())
            return "updated"

        self.client.maintain.side_effect = update
        ui._tick()
        ui.update()
        ui.update()
        ui.quit()
        ui.hide()
        ui._tick()
        self.assertTrue(ui.pending)
        ui.window.widget.hide.assert_not_called()
        self.dispatch()  # Stale poll result.
        ui._accept.assert_not_called()
        self.dispatch()
        self.client.request.assert_called_once_with("status", launch=False)
        self.client.maintain.assert_called_once_with("update")
        self.assertNotEqual(workers, [get_ident()])
        self.assertIs(ui.relaunch_background, False)
        ui.app.quit.assert_called_once_with()
        self.client.relaunch.assert_not_called()

    def test_current_keeps_the_desktop(self):
        self.client.maintain.return_value = "current"
        self.ui.update()
        self.dispatch()
        self.ui.window.message.assert_called_with(self.ui.t["macCurrent"])
        self.assertFalse(self.ui.closed or self.ui.pending)
        self.client.request.assert_not_called()

    def test_uninstall_closes_without_another_confirmation_or_restart(self):
        self.ui.page = "uninstall"
        self.client.maintain.return_value = "removed"
        self.ui.uninstall()
        self.dispatch()
        self.client.maintain.assert_called_once_with("uninstall")
        self.ui.window.message.assert_not_called()
        self.ui.app.quit.assert_called_once_with()
        self.assertIsNone(self.ui.relaunch_background)

    def test_failed_maintenance_reconnects_then_resumes_polling(self):
        ui = self.ui
        for page, trigger, code in (("settings", ui.update, "macFailed"),
                                    ("uninstall", ui.uninstall, "removeFailed")):
            ui.page = page
            self.client.maintain.side_effect = Error(code)
            trigger()
            self.dispatch()
            ui.window.message.assert_called_with(ui.t[code])
            self.dispatch()
            self.client.request.assert_called_with("status", launch=True)
            self.assertFalse(ui.pending or ui.closed)
            self.assertEqual(ui.page, page)
            ui.window.container.set_sensitive.assert_called_with(True)
            ui.tray.close.assert_not_called()
            ui._tick()
            self.dispatch()
            self.client.request.assert_called_with("status", launch=False)

    def test_cli_replacement_preserves_hidden_window(self):
        self.ui.window.widget.get_visible.return_value = False
        self.client.request.side_effect = Error("replaced")
        self.ui._tick()
        self.dispatch()
        self.assertIs(self.ui.relaunch_background, True)
        self.ui.app.quit.assert_called_once_with()

    def test_cli_replacement_preserves_visible_window(self):
        self.ui.window.widget.get_visible.return_value = True
        self.client.request.side_effect = Error("replaced")
        self.ui.call("status")
        self.dispatch()
        self.assertIs(self.ui.relaunch_background, False)
        self.ui.app.quit.assert_called_once_with()

    def test_relaunch_waits_for_application_exit(self):
        from dotcharm.desktop import app
        with patch.object(app, "Gtk") as gtk, patch.object(app, "Controller") as factory, \
                patch.object(app, "install_styles"):
            application = gtk.Application.return_value

            def run(args):
                request = Mock()
                request.get_arguments.return_value = args
                application.connect.call_args.args[1](application, request)
                self.client.relaunch.assert_not_called()
                return 0

            application.run.side_effect = run
            for background in (True, False, None):
                self.client.relaunch.reset_mock()
                factory.return_value.relaunch_background = background
                self.assertEqual(app.start(self.client), 0)
                if background is None:
                    self.client.relaunch.assert_not_called()
                else:
                    self.client.relaunch.assert_called_once_with(background=background)

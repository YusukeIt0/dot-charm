"""Page routing and desktop polling during service state changes."""
from pathlib import Path
from queue import Queue
import unittest
from unittest.mock import Mock, call, patch

from dotcharm.paths import Layout
from dotcharm.protocol import Error

try:
    from dotcharm.desktop.flow import main_page, transition
except (ImportError, ValueError):
    main_page = None

try:
    from dotcharm.desktop import controller
except (ImportError, ValueError):
    controller = None


def snapshot(**fields):
    return dict(state="ready", watchUpdate="", usb="unplugged", stopped=False,
                autoDot=False, paired=False, dot="idle") | fields


class Entries(unittest.TestCase):
    def test_login_and_reopen_use_the_same_launcher(self):
        from dotcharm.host.entries import desktop_entry
        home = Path('/home/test user 50%')
        launch = desktop_entry(home)
        self.assertIn('"/home/test user 50%%/.local/share/dot-charm/current/run.py" _desktop', launch)
        self.assertEqual(launch.replace("_desktop", "_background"), desktop_entry(home, background=True))
        with self.assertRaises(Error):
            desktop_entry(Path("/tmp/home\nExec=another"))


@unittest.skipUnless(main_page, "GTK bindings required")
class Navigation(unittest.TestCase):
    def test_reopen(self):
        self.assertEqual(main_page(snapshot()), "watch")
        self.assertEqual(main_page(snapshot(paired=True)), "interrupted")
        self.assertEqual(main_page(snapshot(autoDot=True, dot="confirmed")), "home")
        self.assertEqual(main_page(snapshot(autoDot=True, dot="keyRejected")), "dot")
        self.assertEqual(main_page(snapshot(stopped=True)), "stopped")

    def test_first_reply_and_renewal(self):
        before = snapshot(paired=True, dot="waiting")
        after = snapshot(paired=True, autoDot=True, dot="confirmed")
        self.assertEqual(transition("dot", before, after, False, False), "welcome")
        before.update(autoDot=True)
        self.assertEqual(transition("dot", before, after, False, False), "home")

    def test_edit_and_usb_keep_focus(self):
        new = snapshot(state="offline")
        self.assertEqual(transition("dot", snapshot(), new, True, False), "dot")
        self.assertEqual(transition("watch", snapshot(), new, False, True), "watch")
        for page in ("settings", "pet", "uninstall"):
            self.assertEqual(transition(page, snapshot(), new, False, False), page)
        new.update(usb="writing")
        self.assertEqual(transition("watch", snapshot(), new, False, False), "watch")
        self.assertEqual(transition("dot", snapshot(), snapshot(stopped=True), True, False), "stopped")


@unittest.skipUnless(controller, "GTK and AppIndicator bindings required")
class Polling(unittest.TestCase):
    def setUp(self):
        # Run the real request worker and advance GLib timers without sleeping.
        self.timers = {}
        self.queue = Queue()

        def schedule(delay, callback):
            key = object()
            self.timers[key] = (delay, callback)
            return key

        loop = Mock(timeout_add=schedule, source_remove=self.timers.pop,
                    idle_add=lambda *args: self.queue.put(args))
        patches = patch.multiple(controller, GLib=loop, Window=Mock(), Tray=Mock(),
                                 DotForm=Mock(), label=Mock())
        patches.start()
        self.addCleanup(patches.stop)
        root = Path(__file__).resolve().parents[1]
        self.client = Mock(layout=Layout(root, root, root))
        self.client.can_manage.return_value = False
        self.client.request.return_value = snapshot(autoDot=True, dot="confirmed",
                                                    sync="confirm", language="en")
        self.ui = controller.Controller(Mock(), self.client)
        self.addCleanup(self.ui.worker.shutdown)
        self.ui.dot.editing = False
        self.ui.redraw = Mock()
        widget = self.ui.window.widget
        widget.get_visible.return_value = False
        widget.show.side_effect = lambda: setattr(widget.get_visible, "return_value", True)
        widget.hide.side_effect = lambda: setattr(widget.get_visible, "return_value", False)

    def dispatch(self):
        callback, *args = self.queue.get(timeout=3)
        self.assertFalse(callback(*args))

    def requests_per_minute(self):
        self.client.request.reset_mock()
        elapsed = 0
        while True:
            (delay, tick), = self.timers.values()
            elapsed += delay
            if elapsed > 60000:
                return self.client.request.call_count
            self.assertTrue(tick())
            self.dispatch()

    def test_idle_tray_and_immediate_reopen(self):
        ui = self.ui
        ui.start(silent=False)
        self.dispatch()
        self.assertEqual(self.requests_per_minute(), 66)
        ui.hide()
        self.assertEqual(self.requests_per_minute(), 12)
        ui.tray.refresh.reset_mock()
        self.client.request.return_value = dict(ui.s, state="offline")
        ui._tick()
        self.dispatch()
        ui.tray.refresh.assert_called_once()
        self.client.request.reset_mock()
        self.client.request.return_value = dict(ui.s, stopped=True, state="idle", dot="idle")
        ui.show()
        ui.show()
        self.dispatch()
        self.client.request.assert_called_once_with("status", launch=False)
        self.assertEqual(ui.page, "stopped")
        self.assertEqual(self.requests_per_minute(), 66)
        ui.close()
        self.assertFalse(self.timers)

    def test_background_watch_setup(self):
        ui = self.ui
        self.client.request.return_value.update(autoDot=False, dot="idle")
        ui.start(silent=True)
        self.dispatch()
        self.assertEqual(ui.page, "watch")
        ui._tick()
        self.dispatch()
        self.client.request.assert_called_with("status", launch=False)
        self.assertEqual(self.timers[ui.timer][0], 5000)
        ui.show()
        self.dispatch()
        self.client.request.assert_called_with("usb", launch=False, action="detect")
        ui.hide()
        ui.show()  # The cancellation already returns a fresh snapshot.
        self.dispatch()
        self.client.request.assert_called_with("usb", launch=True, action="cancel")
        self.assertFalse(ui.polling)

    def test_launcher_wins_over_an_in_flight_closed_poll(self):
        ui = self.ui
        ui.start(silent=True)
        self.dispatch()
        self.client.request.reset_mock()
        self.client.request.side_effect = [Error("closed"), dict(ui.s, stopped=True), Error("closed")]
        ui._tick()
        ui.show(launch=True)
        self.dispatch()
        self.dispatch()
        self.assertEqual(self.client.request.call_args_list,
                         [call("status", launch=False), call("status", launch=True)])
        self.assertFalse(ui.closed)
        self.assertEqual(ui.page, "stopped")
        ui.hide()
        ui._tick()
        self.dispatch()
        self.client.request.assert_called_with("status", launch=False)
        self.assertTrue(ui.closed)

    def test_fast_tray_updates_during_work(self):
        ui = self.ui
        ui.start(silent=True)
        self.dispatch()
        for work in (dict(usb="writing"), dict(watchUpdate="watchRestarting"),
                     dict(state="preparing"), dict(dot="starting"), dict(sync="checking")):
            ui._accept(dict(self.client.request.return_value, **work))
            self.assertEqual(self.timers[ui.timer][0], 900)
            ui._accept(self.client.request.return_value)
            self.assertEqual(self.timers[ui.timer][0], 5000)

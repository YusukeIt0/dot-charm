"""Page routing is deterministic even during service state changes."""
import unittest

try:
    from dotcharm.desktop.flow import main_page, transition
except (ImportError, ValueError):
    main_page = None


def snapshot(**fields):
    return dict(state="ready", watchUpdate="", usb="unplugged", stopped=False,
                autoDot=False, paired=False, dot="idle") | fields


class Entries(unittest.TestCase):
    def test_login_and_reopen_use_the_same_launcher(self):
        from pathlib import Path
        from dotcharm.host.entries import desktop_entry
        from dotcharm.protocol import Error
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

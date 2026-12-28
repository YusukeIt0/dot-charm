"""Exercise the private watch pipe with fixtures only."""
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from dotcharm.host import usb
from dotcharm.paths import Layout


DEVICE = dict(State="detected", Port="/dev/ttyACM0", Selection="a" * 64)
RESET = dict(DEVICE, Selection="b" * 64)
HARDWARE = "c" * 64


class WatchSelection(unittest.TestCase):
    def setUp(self):
        self.watch = usb.Watch(None)
        helper = patch.object(usb, "_exchange")
        self.exchange = helper.start()
        self.addCleanup(helper.stop)
        clock = patch.object(usb, "time")
        clock.start()
        self.addCleanup(clock.stop)

    def perform(self, action, *answers, ready=True):
        self.exchange.reset_mock()
        self.exchange.side_effect = answers
        state = self.watch.perform(action, "zh-Hant", ready)
        actions = [call.kwargs["Action"] for call in self.exchange.call_args_list]
        self.assertEqual(actions, ["detect", action, "detect"] if len(answers) == 3 else ["detect"])
        return state

    def inspect(self, result, ready=True):
        return self.perform("inspect", DEVICE, dict(State=result, Selection=HARDWARE),
                            DEVICE, ready=ready)

    def test_reset_then_explicit_write(self):
        for action in ("install", "blank", "update"):
            with self.subTest(action=action):
                self.watch = usb.Watch(None)
                inspected = dict(State=action, Selection=HARDWARE)
                self.assertEqual(self.perform("inspect", DEVICE, inspected, RESET), action)
                self.exchange.side_effect = [RESET]
                self.assertEqual(self.watch.detect(), action)
                self.assertEqual(self.perform(action, RESET, dict(State="installed"), RESET),
                                 "installed")
                self.assertEqual(self.exchange.call_args_list[1].kwargs, dict(
                    Action=action, Port=DEVICE["Port"], Language="zh-Hant", Selection=HARDWARE))
                self.assertEqual(self.perform(action, RESET), "usbRetry")

    def test_unusable_or_unrelated_device(self):
        for state in ("multiple", "unplugged", "usbPermission", "usbRetry"):
            self.assertEqual(self.perform("inspect", dict(State=state)), state)
        for answer in ({}, dict(DEVICE, Port="/dev/ttyS0"), dict(DEVICE, Selection="a" * 63),
                       dict(DEVICE, Selection="X" * 64), dict(DEVICE, State="install")):
            self.assertEqual(self.perform("inspect", answer), "usbRetry")

    def test_reset_gap_only_waits_for_a_single_device(self):
        absent = dict(State="unplugged")
        inspected = dict(State="update", Selection=HARDWARE)
        self.exchange.side_effect = [DEVICE, inspected, absent, RESET]
        self.assertEqual(self.watch.perform("inspect", "ja", True), "update")
        self.assertEqual(self.perform("update", RESET, dict(State="installed"), RESET), "installed")
        self.exchange.side_effect = [RESET, inspected, absent, dict(State="multiple")]
        self.assertEqual(self.watch.perform("inspect", "ja", True), "multiple")
        self.assertEqual(self.perform("update", RESET), "usbRetry")
        self.exchange.side_effect = [RESET, inspected] + [absent] * 8
        self.assertEqual(self.watch.perform("inspect", "ja", True), "unplugged")
        self.assertEqual(self.perform("update", RESET), "usbRetry")

    def test_recovery_and_unsupported_survive_a_reset_gap(self):
        absent = dict(State="unplugged")
        self.assertEqual(self.inspect("recover", ready=False), "recover")
        self.exchange.side_effect = [DEVICE, dict(State="restored"), absent, RESET]
        self.assertEqual(self.watch.perform("recover", "ja", False), "restored")
        self.exchange.side_effect = [RESET, dict(State="unsupported"), absent, DEVICE]
        self.assertEqual(self.watch.perform("inspect", "ja", True), "unsupported")
        self.assertEqual(self.perform("recover", DEVICE), "usbRetry")

    def test_reset_waits_for_udev_but_preserves_persistent_errors(self):
        for state in ("usbPermission", "usbRetry"):
            self.watch = usb.Watch(None)
            transient = dict(State=state)
            checked = dict(State="update", Selection=HARDWARE)
            self.exchange.side_effect = [DEVICE, checked, transient, RESET]
            self.assertEqual(self.watch.perform("inspect", "ja", True), "update")
            self.exchange.side_effect = [RESET, checked] + [transient] * 8
            self.assertEqual(self.watch.perform("inspect", "ja", True), state)
            self.assertEqual(self.perform("update", RESET), "usbRetry")
            self.assertEqual(self.perform("inspect", DEVICE, ready=False), "detected")
            self.assertEqual(self.inspect("recover", ready=False), "recover")
            self.exchange.side_effect = [DEVICE, dict(State="restored"), transient, RESET]
            self.assertEqual(self.watch.perform("recover", "ja", False), "restored")

    def test_changed_device_requires_another_check(self):
        self.assertEqual(self.inspect("update"), "update")
        self.assertEqual(self.perform("update", RESET), "detected")
        self.assertEqual(self.perform("update", RESET), "usbRetry")
        other = dict(RESET, Port="/dev/ttyACM1")
        self.assertEqual(self.perform("inspect", RESET, dict(State="install", Selection=HARDWARE),
                                      other), "detected")
        self.assertEqual(self.perform("install", other), "usbRetry")
        self.assertEqual(self.perform("inspect", DEVICE), "detected")

    def test_cancel_wrong_action_and_new_check_revoke_selection(self):
        self.assertEqual(self.inspect("install"), "install")
        self.assertEqual(self.watch.cancel(), "detected")
        self.assertEqual(self.perform("install", DEVICE), "usbRetry")
        self.assertEqual(self.inspect("install"), "install")
        self.assertEqual(self.perform("blank", DEVICE), "usbRetry")
        self.assertEqual(self.perform("install", DEVICE), "usbRetry")
        self.assertEqual(self.inspect("install"), "install")
        self.assertEqual(self.inspect("unsupported"), "unsupported")
        self.assertEqual(self.exchange.call_args_list[1].kwargs["Selection"], "")
        self.assertEqual(self.perform("install", DEVICE), "usbRetry")

    def test_offline_allows_only_recovery(self):
        self.assertEqual(self.inspect("current", ready=False), "needsNetwork")
        self.assertEqual(self.inspect("update"), "update")
        self.assertEqual(self.perform("update", DEVICE, ready=False), "needsNetwork")
        self.assertEqual(self.perform("update", DEVICE), "usbRetry")
        self.assertEqual(self.inspect("recover", ready=False), "recover")
        self.assertEqual(self.perform("recover", DEVICE, dict(State="restored"), DEVICE,
                                      ready=False), "restored")
        self.assertEqual(self.perform("recover", DEVICE), "usbRetry")

    def test_failed_write_cannot_rebind_after_reset(self):
        self.assertEqual(self.inspect("update"), "update")
        failed = dict(State="recover", Selection=HARDWARE)
        self.assertEqual(self.perform("update", DEVICE, failed, RESET), "usbRetry")
        self.assertEqual(self.perform("recover", RESET), "usbRetry")

    def test_failed_write_only_offers_recovery_for_the_same_board(self):
        self.assertEqual(self.inspect("blank"), "blank")
        failed = dict(State="recover", Selection="d" * 64)
        self.assertEqual(self.perform("blank", DEVICE, failed, DEVICE), "usbRetry")
        self.assertEqual(self.perform("recover", DEVICE), "usbRetry")
        self.assertEqual(self.inspect("blank"), "blank")
        failed = dict(State="recover", Selection=HARDWARE)
        self.assertEqual(self.perform("blank", DEVICE, failed, DEVICE), "recover")
        self.assertEqual(self.perform("recover", DEVICE, dict(State="restored"), DEVICE,
                                      ready=False), "restored")

    def test_bad_inspection_cannot_grant_a_write(self):
        for reply in ({}, dict(State="installed"), dict(State="update", Selection="c" * 63),
                      dict(State="unknown", Selection=HARDWARE)):
            self.assertEqual(self.perform("inspect", DEVICE, reply, DEVICE), "usbRetry")
            self.assertEqual(self.perform("update", DEVICE), "usbRetry")


class WatchPipe(unittest.TestCase):
    def test_private_input_and_bounded_output(self):
        with TemporaryDirectory() as tmp, patch.dict(os.environ, {"TEST_IGNORE": "fixture"}):
            root = Path(tmp)
            layout = Layout(root, root, root / "config")
            helper = layout.helper("watch")
            helper.parent.mkdir()
            watch = usb.Watch(layout)
            self.assertEqual(watch.detect(), "usbRetry")
            for output, exit_code, expected in [
                    (json.dumps(DEVICE), 0, "detected"), (json.dumps(DEVICE), 1, "usbRetry"),
                    ("invalid", 0, "usbRetry"), ('{"State":[]}', 0, "usbRetry"),
                    (json.dumps(DEVICE) + " " * 131072, 0, "usbRetry")]:
                helper.write_text(f"""#!{sys.executable}
import json, os, sys
assert len(sys.argv) == 1 and "TEST_IGNORE" not in os.environ
assert os.environ["XDG_CONFIG_HOME"] == {str(layout.config)!r}
assert json.load(sys.stdin) == {{"Action": "detect"}}
print({output!r})
sys.exit({exit_code})
""")
                helper.chmod(0o700)
                self.assertEqual(watch.detect(), expected)

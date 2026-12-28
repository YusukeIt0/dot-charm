from dataclasses import replace
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

from dotcharm.host import server
from dotcharm.host.settings import Settings
from dotcharm.paths import Layout
from dotcharm.protocol import Error


PAIR = {"tunnelID": "tunnel_" + "f" * 18, "apiKey": "sk-" + "a" * 24}


class Server(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        self.layout = Layout(root, root / "My Home", root / "my config")
        self.layout.prepare()
        (root / "server").touch()
        self.settings = Settings(self.layout)
        self.units, self.store = root / "units", root / "store"
        self.units.mkdir()
        self.uid = os.getuid() or 1000
        self.target = self.store / f"dot-charm-{self.uid}"
        self.backup = self.target.with_suffix(".previous")
        self.unit = self.units / (self.target.name + ".service")
        self.active = self.enabled = False
        self.quiesce = Mock()
        for context in (patch.object(server, "_UNITS", self.units), patch.object(server, "_STORE", self.store),
                        patch.object(server, "_ready", self.ready), patch.object(server, "_admin", self.admin)):
            context.start()
            self.addCleanup(context.stop)
        self.fail = ""

    def manage(self, action, *args):
        # Keep filesystem ownership checks real when tests run as container root.
        with patch.object(server, "os", wraps=os) as host:
            host.getuid.return_value = self.uid
            host.O_WRONLY, host.O_CREAT = os.O_WRONLY, os.O_CREAT
            host.O_NOFOLLOW, host.O_NONBLOCK = os.O_NOFOLLOW, os.O_NONBLOCK
            server.manage(self.layout, action, *args, quiesce=self.quiesce)

    def admin(self, *args, data=b"", allowed=(0,)):
        if not args:
            return True
        self.assertFalse(any(value in str(args) for value in PAIR.values()))
        command = args[0]
        if command == "systemctl":
            op = args[1]
            if op == "is-enabled":
                return self.enabled
            if op == "is-active":
                return self.active
            if op in ("start", "stop", "restart"):
                self.active = op != "stop"
            if op in ("enable", "disable"):
                self.enabled = op == "enable"
        elif command == "systemd-creds":
            if args[1] == "encrypt":
                self.assertIn("--with-key=host", args)
                self.assertEqual(args[-2], "-")
                self.assertEqual(json.loads(data)["pair"], PAIR)
                # Model the opaque ciphertext using only its test slot.
                args[-1].write_text(json.loads(data)["slot"] if self.fail != "encrypt" else "corrupt")
            elif args[-2].read_text() == "corrupt":
                raise Error("service")
        elif command == "install":
            self.assertEqual(args[-2], "/dev/stdin")
            args[-1].write_bytes(data)
        elif command == "ln":
            os.link(*args[-2:])
            if self.fail == "link":
                raise Error("service")
        elif command == "mv":
            if self.fail == "replace" and args[-1] == self.target:
                raise Error("service")
            os.replace(*args[-2:])
        elif command == "test":
            if args[1:3] == ("!", "-e"):
                return not args[-1].exists()
            self.assertEqual(args[2], "-ef")
            return args[1].exists() and args[-1].exists() and args[1].samefile(args[-1])
        elif command == "rm":
            args[-1].unlink(missing_ok=True)
        elif command == "mkdir":
            args[-1].mkdir(exist_ok=True)
        else:
            self.assertEqual(command, "chmod")
        return True

    def ready(self, layout, name):
        self.assertTrue(self.active)
        if self.target.exists() and self.fail != "stale":
            previous = self.settings.read("en")
            self.settings.write(previous.new_key(self.target.read_text()))
        if self.fail == "launch":
            raise Error("service")

    def test_user_unit(self):
        text = server._unit(self.layout, self.uid, True)
        self.assertIn(f"User={self.uid}\n", text)
        self.assertIn(f"LoadCredentialEncrypted={self.target.name}:{self.target}", text)
        self.assertIn('ExecStart=/usr/bin/python3 -I -B "', text)
        self.assertIn('My Home/.local/share/dot-charm/current/run.py" _service', text)
        self.assertNotIn("LoadCredentialEncrypted", server._unit(self.layout, self.uid, False))
        for value in PAIR.values():
            self.assertNotIn(value, text)
        with self.assertRaises(Error):
            server._unit(self.layout, 0, True)
        for path in ("a\nUser=root", 'a"', "a\\", "%u", "$HOME"):
            with self.assertRaises(Error):
                server._unit(replace(self.layout, home=self.layout.home / path), self.uid, False)

    def test_reinstall_commands_and_managed_restart_preserve_boot_preference(self):
        self.manage("enable")
        for action, enabled in (("enable", True), ("start", False)):
            self.manage("disable")
            self.manage(action)
            self.assertTrue(self.active)
            self.assertEqual(self.enabled, enabled)
            self.manage("restart")
            self.assertTrue(self.active)
            self.assertEqual(self.enabled, enabled)

    def test_first_save_and_explicit_replace(self):
        self.manage("save", PAIR)
        old = self.target.read_bytes()
        self.assertTrue(self.active and self.enabled)
        with self.assertRaisesRegex(Error, "^confirm$"):
            self.manage("save", PAIR)
        self.assertEqual(self.target.read_bytes(), old)
        self.manage("save", PAIR, True)
        self.assertNotEqual(self.target.read_bytes(), old)
        self.assertEqual(list(self.store.iterdir()), [self.target])
        self.assertEqual(self.settings.read("en").slot, self.target.read_text())

    def test_recovery_status_requires_server_and_pairing(self):
        prefs = self.settings.read("ja")
        for invalid in (prefs, prefs.new_key("a" * 32)):
            self.settings.write(invalid)
            with self.assertRaisesRegex(Error, "^service$"):
                server.recovery_status(self.layout)
        self.settings.write(replace(prefs, paired=True, slot="a" * 32))
        self.assertEqual(server.recovery_status(self.layout),
                         dict(server=True, paired=True, saved=True, language="ja"))
        (self.layout.bundle / "server").unlink()
        with self.assertRaisesRegex(Error, "^service$"):
            server.recovery_status(self.layout)

    def test_restored_home_and_missing_key_require_confirmed_enrollment(self):
        prefs = replace(self.settings.read("ja"), paired=True, slot="a" * 32, resume=True)
        self.settings.write(prefs)
        for unit in (None, False, True):
            with self.subTest(enrolled=unit):
                if unit is not None:
                    self.unit.write_text(server._unit(self.layout, self.uid, unit))
                with self.assertRaisesRegex(Error, "^confirm$"):
                    self.manage("save", PAIR)
                self.fail = "launch"
                with self.assertRaisesRegex(Error, "^service$"):
                    self.manage("save", PAIR, True)
                self.assertEqual(self.settings.read("en"), prefs)
                self.assertFalse(self.active or self.target.exists() or self.backup.exists())
                self.fail = ""
                self.manage("save", PAIR, True)
                self.assertTrue(self.active and self.enabled)
                self.assertIn("LoadCredentialEncrypted", self.unit.read_text())
                self.assertEqual(self.settings.read("en"), prefs.new_key(self.target.read_text()))
                self.assertEqual(list(self.store.iterdir()), [self.target])
                self.target.unlink()
                self.active = False
                self.settings.write(prefs)

    def test_first_enrollment_interrupted_before_unit_and_slot(self):
        self.store.mkdir(exist_ok=True)
        prefs = replace(self.settings.read("ja"), paired=True, stopped=True)
        for plain in (True, False):
            for leftover in (self.target, self.backup):
                self.settings.write(prefs)
                if plain:
                    self.unit.write_text(server._unit(self.layout, self.uid, False))
                else:
                    self.unit.unlink(missing_ok=True)
                self.target.unlink(missing_ok=True)
                leftover.write_text("a" * 32)
                self.assertFalse(server.recovery_status(self.layout)["saved"])
                with self.assertRaisesRegex(Error, "^confirm$"):
                    self.manage("save", PAIR)
                self.assertEqual(leftover.read_text(), "a" * 32)
                self.assertEqual(self.settings.read("en"), prefs)
                self.manage("save", PAIR, True)
                self.assertNotEqual(self.target.read_text(), "a" * 32)
                self.assertEqual(self.settings.read("en"), prefs.new_key(self.target.read_text()))
                self.assertFalse(self.backup.exists())

    def test_retry_after_leftover_backup_and_failed_move(self):
        self.manage("save", PAIR)
        old = self.target.read_bytes()
        self.backup.write_text("a" * 32)
        self.fail = "replace"
        with self.assertRaisesRegex(Error, "^service$"):
            self.manage("save", PAIR, True)
        self.assertEqual(self.target.read_bytes(), old)
        self.assertEqual(list(self.store.iterdir()), [self.target])
        self.fail = ""
        self.manage("save", PAIR, True)
        self.assertNotEqual(self.target.read_bytes(), old)
        self.assertEqual(list(self.store.iterdir()), [self.target])

    def test_only_valid_backup_survives_failed_recovery(self):
        self.manage("save", PAIR)
        old = self.target.read_bytes()
        self.target.replace(self.backup)
        self.target.write_text("corrupt")
        with self.assertRaisesRegex(Error, "^storage$"):
            self.manage("save", PAIR, True)
        self.assertEqual(self.target.read_text(), "corrupt")
        self.assertEqual(self.backup.read_bytes(), old)
        self.target.unlink()
        self.fail = "launch"
        with self.assertRaisesRegex(Error, "^service$"):
            self.manage("save", PAIR, True)
        self.assertEqual(self.target.read_bytes(), old)
        self.assertEqual(list(self.store.iterdir()), [self.target])

    def test_enable_before_setup_and_disabled_upgrade(self):
        self.manage("enable")
        self.assertNotIn("LoadCredentialEncrypted", self.unit.read_text())
        self.manage("save", PAIR)
        old = self.target.read_bytes()
        self.manage("disable")
        self.assertFalse(self.active or self.enabled)
        self.assertTrue(self.unit.exists())
        self.manage("start")
        self.assertTrue(self.active)
        self.assertFalse(self.enabled)
        self.manage("stop")
        self.manage("enable")
        self.assertTrue(self.active and self.enabled)
        self.assertEqual(self.target.read_bytes(), old)

    def test_editing_keys_preserves_disabled_startup(self):
        self.manage("enable")
        self.manage("disable")
        self.manage("save", PAIR)
        self.assertTrue(self.active)
        self.assertFalse(self.enabled)
        first = self.target.read_bytes()
        self.manage("disable")
        self.manage("save", PAIR, True)
        self.assertNotEqual(self.target.read_bytes(), first)
        self.assertTrue(self.active)
        self.assertFalse(self.enabled)
        self.manage("enable")
        self.assertTrue(self.enabled)

    def test_failed_replacement_keeps_credential_and_resume_consent(self):
        self.manage("save", PAIR)
        old = self.target.read_bytes()
        prefs = replace(self.settings.read("en"), paired=True, resume=True)
        self.settings.write(prefs)
        for self.fail in ("encrypt", "link", "replace", "stale", "launch"):
            with self.assertRaises(Error):
                self.manage("save", PAIR, True)
            self.assertEqual(self.target.read_bytes(), old)
            self.assertEqual(self.settings.read("en"), prefs)
            self.assertTrue(self.active and self.enabled)
            self.assertEqual(list(self.store.iterdir()), [self.target])

    def test_failed_enrollment_restores_prior_unit(self):
        self.fail = "launch"
        with self.assertRaises(Error):
            self.manage("save", PAIR)
        self.assertFalse(self.unit.exists() or self.target.exists() or self.enabled or self.active)
        self.fail = ""
        self.manage("enable")
        self.manage("disable")
        old = self.unit.read_bytes()
        self.fail = "launch"
        with self.assertRaises(Error):
            self.manage("save", PAIR)
        self.assertEqual(self.unit.read_bytes(), old)
        self.assertFalse(self.target.exists() or self.enabled or self.active)

    def test_reject_locked_or_busy_before_change(self):
        self.manage("save", PAIR)
        old = self.target.read_bytes()
        self.quiesce.side_effect = Error("busy")
        with self.assertRaisesRegex(Error, "^busy$"):
            self.manage("save", PAIR, True)
        self.assertEqual(old, self.target.read_bytes())

    def test_explicit_reenrollment_after_host_key_loss(self):
        self.manage("save", PAIR)
        self.target.write_text("corrupt")
        with self.assertRaisesRegex(Error, "^confirm$"):
            self.manage("save", PAIR)
        self.fail = "launch"
        with self.assertRaisesRegex(Error, "^service$"):
            self.manage("save", PAIR, True)
        self.assertEqual(self.target.read_text(), "corrupt")
        self.fail = ""
        self.manage("save", PAIR, True)
        self.assertEqual(self.target.read_text(), self.settings.read("en").slot)
        self.assertFalse(self.backup.exists())


class Privileges(unittest.TestCase):
    @patch("subprocess.run")
    def test_only_fixed_programs_and_private_input(self, run):
        run.return_value.returncode = 0
        server._admin()
        self.assertEqual(run.call_args.args[0], ["/usr/bin/sudo", "-v"])
        server._admin("systemd-creds", "encrypt", "-", "output", data=b"fixture")
        args, kwargs = run.call_args
        self.assertEqual(args[0], ["/usr/bin/sudo", "-n", "--", "/usr/bin/systemd-creds", "encrypt", "-", "output"])
        self.assertEqual(kwargs["input"], b"fixture")
        self.assertEqual(kwargs["stdout"], subprocess.DEVNULL)
        self.assertEqual(kwargs["stderr"], subprocess.DEVNULL)
        self.assertEqual(kwargs["env"], {"PATH": "/usr/bin:/bin"})
        run.return_value.returncode = 1
        with self.assertRaisesRegex(Error, "^permission$"):
            server._admin()

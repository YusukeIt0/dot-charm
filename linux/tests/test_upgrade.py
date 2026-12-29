"""Drive the real release switch with isolated homes and synthetic sessions."""
from dataclasses import replace
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

from dotcharm.client import Client
from dotcharm.core.session import Preferences
from dotcharm.host.installation import Installation
from dotcharm.host.settings import Settings
from dotcharm.host.upgrade import Upgrade
from dotcharm.paths import Layout
from dotcharm.protocol import Error


class UpgradeTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        home = Path(tmp.name).resolve()
        self.layout = Layout(home / "dev", home, home / ".config")
        self.layout.prepare()
        self.files = Installation(self.layout)
        self.root = self.files.root
        self.root.mkdir(mode=0o700, parents=True)
        self.prefs = Preferences("ja", stopped=True, paired=True, slot="a"*32, resume=True)
        Settings(self.layout).write(self.prefs)
        self.client = Mock()
        self.client.request.side_effect = Error("closed")
        self.server = self.mock("server.installed", False)
        self.enabled = self.mock("server.boot_enabled", False)
        self.mock("packages.prepare", None)
        self.mock("check", None)
        self.desktop = self.enterContext(patch("dotcharm.host.installation.desktop_session", return_value=True))
        self.enterContext(patch.dict(os.environ, {}, clear=True))
        self.mock("subprocess.Popen", None)
        self.message = self.enterContext(patch("builtins.print"))

    def mock(self, name, result):
        return self.enterContext(patch("dotcharm.host.upgrade." + name, return_value=result))

    def stage(self, version):
        bundle = Path(self.enterContext(TemporaryDirectory(dir=self.root))) / "bundle"
        (bundle / "Resources").mkdir(parents=True)
        (bundle / "Resources/version").write_text(version + "\n")
        return self.operation(bundle)

    def operation(self, bundle):
        return Upgrade(replace(self.layout, bundle=bundle), lambda _: self.client)

    def install(self, version="1.0.0"):
        self.stage(version).install(version, version != "1.0.0")
        return self.files.active()

    def test_update_preserves_data_mode_and_disabled_login(self):
        old = self.install()
        path = self.layout.config / "autostart/dot-charm.desktop"
        first = path.read_text() + "Hidden=true\n"
        path.write_text(first)
        self.desktop.return_value = False
        data = self.layout.root / "Models"
        data.mkdir()
        (data / "model").write_bytes(b"model")
        new = self.install("1.1.0")
        self.assertNotEqual(new, old)
        self.assertEqual(path.read_text(), first)
        self.assertFalse((new / "server").exists())
        self.client.quiesce.assert_not_called()
        path.unlink()
        last = self.install("1.1.1")
        self.assertFalse(old.exists())
        self.assertTrue(new.exists())
        self.assertFalse(path.exists())
        self.client.request.side_effect = None
        self.operation(last).uninstall()
        self.assertFalse(os.path.lexists(self.files.current))
        self.assertFalse(any(os.path.lexists(p) for p in self.files.entries(True)))
        self.assertEqual(Settings(self.layout).read("en"), self.prefs)
        self.assertEqual((data / "model").read_bytes(), b"model")

    def test_explicit_reinstall_mode_preserves_settings_unless_bound_to_a_store(self):
        self.desktop.return_value = False
        prefs = replace(self.prefs, resume=False, slot="")
        Settings(self.layout).write(prefs)
        old = self.install()
        self.operation(old).uninstall()
        os.environ["DOT_CHARM_MODE"] = "desktop"
        self.server.return_value = True
        with self.assertRaisesRegex(Error, "storage"):
            self.install()
        self.server.return_value = False
        Settings(self.layout).write(self.prefs)
        with self.assertRaisesRegex(Error, "storage"):
            self.install()
        Settings(self.layout).write(prefs)
        new = self.install()
        self.assertFalse((new / "server").exists())
        self.assertTrue(self.files.login_entry.exists())
        self.assertTrue((self.layout.home / ".local/share/applications/dot-charm.desktop").exists())
        self.assertEqual(Settings(self.layout).read("en"), prefs)
        os.environ["DOT_CHARM_MODE"] = "server"
        current = self.install("1.1.0")
        self.assertFalse((current / "server").exists())
        self.assertEqual(Settings(self.layout).read("en"), prefs)

    def test_home_on_another_volume(self):
        alias = self.layout.home / "alias"
        alias.symlink_to(self.layout.home)
        self.layout = replace(self.layout, home=alias)
        first = self.install()
        new = self.install("1.1.0")
        self.assertNotEqual(new, first)
        files = Installation(replace(self.layout, bundle=new))
        self.assertTrue(Client(files.layout, installation=files).can_manage())
        files.check()
        self.operation(new).uninstall()
        self.assertIsNone(files.active())

    def test_native_architecture_among_multiple_installed_libraries(self):
        from dotcharm.host.packages import missing
        with patch("dotcharm.host.packages.subprocess.run") as query:
            query.return_value.returncode = 0
            for output in (b"amd64 installed\ni386 installed\n", b"all installed\n"):
                query.return_value.stdout = output
                self.assertFalse(missing(True))
            query.return_value.stdout = b"i386 installed\namd64 config-files\n"
            self.assertIn("libfreetype6", missing(False))
            for desktop in (True, False):
                self.assertIn("libopenblas0-pthread", missing(desktop))

    def test_reinstall_respects_disabled_login_and_recovers_partial_removal(self):
        original = self.install()
        login = self.files.login_entry
        login.write_text(login.read_text() + "Hidden=true\n")
        operation = self.operation(original)
        with patch.object(operation.files, "unlink", side_effect=PermissionError), self.assertRaises(PermissionError):
            operation.uninstall()
        self.assertIsNone(self.files.active())
        new = self.install()
        contents = login.read_text()
        self.assertIn("Hidden=true", contents)
        login.unlink()
        login.write_text(contents)
        self.operation(new).uninstall()
        new = self.install()
        self.assertEqual(login.read_text(), contents)
        login.unlink()
        self.operation(new).uninstall()
        self.install()
        self.assertFalse(login.exists())

    def test_failed_preflight_does_not_bind_a_profile(self):
        self.desktop.return_value = False
        with patch("dotcharm.host.upgrade.check", side_effect=OSError), self.assertRaises(OSError):
            self.install()
        self.assertFalse(self.files.profile.exists())
        self.desktop.return_value = True
        self.install()
        self.assertTrue(self.files.mode())

    def test_bad_state_and_downgrades_cannot_stop_or_replace_the_app(self):
        old = self.install()
        with self.assertRaises(Error):
            self.install("0.9.0")
        Settings(self.layout).path.write_text('{"version":2}')
        with self.assertRaises(Error):
            self.install("1.1.0")
        self.assertEqual(self.files.active(), old)
        self.client.quiesce.assert_not_called()
        self.assertEqual(Settings(self.layout).path.read_text(), '{"version":2}')

    def test_busy_session_and_health_failure_restore_old_link(self):
        old = self.install()
        self.client.request.side_effect = None
        self.client.quiesce.side_effect = Error("busy")
        with self.assertRaisesRegex(Error, "busy"):
            self.install("1.1.0")
        self.assertEqual(self.files.active(), old)
        self.client.quiesce.side_effect = None
        self.client.request.side_effect = [dict(server=False), Error("service"), Error("closed"), dict(server=False)]
        with self.assertRaisesRegex(Error, "service"):
            self.install("1.1.0")
        self.assertEqual(self.files.active(), old)
        self.assertFalse(self.files.pending.exists())
        self.assertEqual(Settings(self.layout).read("en"), self.prefs)

    def test_interrupt_during_restart_restores_running_version(self):
        old = self.install()
        operation = self.stage("1.1.0")
        self.client.request.side_effect = [dict(server=False), Error("closed")]
        with patch.object(operation, "_start", side_effect=[KeyboardInterrupt, None]) as start:
            with self.assertRaises(KeyboardInterrupt):
                operation.install("1.1.0", True)
            self.assertEqual(start.call_args.args[0], old)
        self.assertEqual(self.files.active(), old)
        self.assertFalse(self.files.pending.exists())

    def test_interrupted_switch_is_reconciled_on_retry(self):
        old = self.install()
        operation = self.stage("1.1.0")
        self.client.request.side_effect = None
        with patch.object(operation, "_start", side_effect=KeyboardInterrupt), \
                patch.object(operation, "_recover", side_effect=[None, KeyboardInterrupt]):
            with self.assertRaises(KeyboardInterrupt):
                operation.install("1.1.0", True)
        failed = self.files.active()
        self.assertNotEqual(failed, old)
        self.assertTrue(self.files.pending.is_file())
        with patch("bootstrap.latest", return_value=("1.1.0", "", "a" * 64)):
            offer = self.operation(failed).files.check_update()
        self.assertEqual(offer, ("1.1.0", "a" * 64))
        self.assertEqual(self.files.active(), failed)
        self.client.request.side_effect = Error("closed")
        with patch.object(Upgrade, "_start") as start:
            self.install(offer[0])
            start.assert_called_once_with(old)
        self.assertFalse(self.files.pending.exists())
        self.assertFalse(failed.exists())
        self.assertEqual(Settings(self.layout).read("en"), self.prefs)

    def test_stopped_unit_stays_stopped_and_active_unit_keeps_boot_preference(self):
        self.desktop.return_value = False
        first = self.install()
        self.assertTrue((first / "server").exists())
        self.server.return_value = True
        self.install("1.1.0")
        self.client.server.assert_not_called()
        self.client.request.side_effect = None
        self.client.request.return_value = dict(server=True)
        last = self.install("1.1.1")
        self.assertEqual([c.args[0] for c in self.client.server.call_args_list], ["restart"])
        self.operation(last).uninstall()
        self.client.server.assert_called_with("disable")

    def test_server_reinstall_restores_the_boot_command(self):
        self.server.return_value = True
        os.environ["DOT_CHARM_MODE"] = "server"
        for enabled in (True, False):
            self.enabled.return_value = enabled
            first = self.install()
            self.assertTrue((first / "server").is_file())
            self.operation(first).uninstall()
            new = self.install()
            action = "enable" if enabled else "start"
            self.assertIn("server " + action, self.message.call_args.args[0])
            self.operation(new).uninstall()

    def test_lost_authorization_does_not_stop_or_switch_the_server(self):
        self.desktop.return_value = False
        old = self.install()
        self.server.return_value = True
        self.client.request.side_effect = None
        self.client.request.return_value = dict(server=True, build=old.name)
        self.client.server.side_effect = Error("permission")
        with self.assertRaisesRegex(Error, "permission"):
            self.install("1.1.0")
        self.client.server.assert_called_once_with("restart")
        self.client.quiesce.assert_not_called()
        self.assertFalse(self.files.pending.exists())
        self.assertEqual(self.files.active(), old)
        self.client.request.return_value["usb"] = "writing"
        with self.assertRaisesRegex(Error, "busy"):
            self.install("1.1.0")
        self.assertEqual(self.files.active(), old)

    def test_collisions_and_stale_clients(self):
        command = self.layout.home / ".local/bin/dot-charm"
        command.parent.mkdir()
        command.write_text("unrelated")
        with self.assertRaises(FileExistsError):
            self.install()
        self.assertEqual(command.read_text(), "unrelated")
        command.unlink()
        old = self.install()
        files = Installation(replace(self.layout, bundle=old))
        client = Client(files.layout, installation=files)
        with files.lock(exclusive=True), self.assertRaisesRegex(Error, "busy"):
            client.request("status")
        self.install("1.1.0")
        with self.assertRaisesRegex(Error, "replaced"):
            client.request("status")

    def test_desktop_check_reads_only_metadata_and_applies_only_the_offer(self):
        bundle = self.install()
        files = Installation(replace(self.layout, bundle=bundle))
        client = Client(files.layout, installation=files)
        digest = "a" * 64
        with patch("bootstrap.latest") as latest, patch("subprocess.Popen") as launch:
            for version in ("0.10.2", "1.0.0"):
                latest.return_value = version, "url", digest
                self.assertIsNone(client.check_update())
            latest.return_value = "1.10.0", "url", digest
            offer = client.check_update()
            self.assertEqual(offer, ("1.10.0", digest))
            latest.side_effect = OSError()
            with self.assertRaisesRegex(Error, "macFailed"):
                client.check_update()
            launch.assert_not_called()
            self.assertEqual(files.active(), bundle)
            result = launch.return_value.__enter__.return_value.wait
            result.return_value = 4
            with self.assertRaisesRegex(Error, "confirm"):
                client.maintain("update", offer)
            self.assertEqual(launch.call_args.args[0][-4:], [bundle / "bootstrap.py", "update", *offer])
            result.return_value = 3
            self.assertEqual(client.maintain("update"), "current")
            self.assertEqual(launch.call_args.args[0][-2:], [bundle / "bootstrap.py", "update"])

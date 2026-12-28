import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from dotcharm.host import secrets
from dotcharm.paths import Layout
from dotcharm.protocol import Error

PAIR = {"tunnelID": "tunnel_" + "a" * 20, "apiKey": "sk-" + "b" * 24}


class Credentials(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.desktop = secrets.Desktop(Layout(self.home, self.home, self.home))
        self.items = {}
        tool = patch.object(subprocess, "run", side_effect=self.tool)
        self.run = tool.start()
        self.addCleanup(tool.stop)

    def tool(self, args, *, input, stdout, stderr, check, timeout):
        self.assertEqual(args[0], "/usr/bin/secret-tool")
        self.assertTrue(check)
        self.assertEqual((stdout, stderr, timeout), (subprocess.PIPE, subprocess.DEVNULL, 20))
        self.assertFalse(any(value in " ".join(args) for value in PAIR.values()))
        command, slot = args[1], args[-1]
        if command == "store":
            self.assertNotIn(slot, self.items)
            self.items[slot] = input
        elif command == "clear":
            del self.items[slot]
        else:
            self.assertEqual(command, "lookup")
            if slot not in self.items:
                raise subprocess.CalledProcessError(1, args)
        return subprocess.CompletedProcess(args, 0, self.items.get(slot, b""))

    def test_replace_keeps_old_slot_until_commit(self):
        old = self.desktop.save(PAIR)
        new = self.desktop.save(dict(PAIR, apiKey="sk-" + "c" * 24))
        self.assertNotEqual(old, new)
        self.assertEqual(self.desktop.load(old), PAIR)
        self.desktop.remove(old)
        self.assertEqual(set(self.items), {new})
        with self.assertRaisesRegex(Error, "^storage$"):
            self.desktop.load(old)

    def test_storage_failure_does_not_clear_old_item(self):
        old = self.desktop.save(PAIR)
        self.run.side_effect = lambda args, **kw: (subprocess.CompletedProcess(args, 0, b"{}")
                                                   if args[1] == "lookup" else self.tool(args, **kw))
        with self.assertRaisesRegex(Error, "^storage$"):
            self.desktop.save(PAIR)
        self.assertEqual(set(self.items), {old})
        for error in (FileNotFoundError(), subprocess.TimeoutExpired("secret-tool", 20)):
            self.run.side_effect = error
            with self.assertRaisesRegex(Error, "^storage$"):
                self.desktop.load(old)
        self.run.reset_mock()
        with self.assertRaisesRegex(Error, "^storage$"):
            self.desktop.remove("../invalid")
        self.run.assert_not_called()

    def test_only_load_explicit_runtime_file(self):
        path = self.home / secrets.credential_name(os.getuid())
        value = dict(slot="f" * 32, pair=PAIR)
        with patch.dict(os.environ, {}, clear=True):
            self.assertIsNone(secrets.server_credential())
            os.environ["CREDENTIALS_DIRECTORY"] = str(self.home)
            with self.assertRaisesRegex(Error, "^storage$"):
                secrets.server_credential()
            path.write_text(json.dumps(value))
            path.chmod(0o400)
            self.assertEqual(secrets.server_credential(), (value["slot"], PAIR))
            path.chmod(0o644)
            with self.assertRaisesRegex(Error, "^storage$"):
                secrets.server_credential()
            path.chmod(0o600)
            for item in ({}, dict(value, slot="invalid"), dict(value, pair={})):
                path.write_text(json.dumps(item))
                with self.assertRaisesRegex(Error, "^storage$"):
                    secrets.server_credential()
            path.unlink()
            path.symlink_to(self.home / "elsewhere")
            with self.assertRaisesRegex(Error, "^storage$"):
                secrets.server_credential()

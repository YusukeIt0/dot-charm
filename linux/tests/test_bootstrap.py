"""Exercise the standalone installer without a network, sudo or an installed copy."""
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
import stat
import tarfile
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from urllib.request import Request

import bootstrap
from dotcharm.host.installation import Installation
from dotcharm.paths import Layout
from dotcharm.protocol import Error


API = "https://api.github.com/repos/YusukeIt0/dot-charm/releases?per_page=100"
BASE = "https://github.com/YusukeIt0/dot-charm/releases/download/"
ASSET = "Dot-charm-linux-x86_64.tar.gz"


def archive(extra=None, version=b"0.10.2\n"):
    data = BytesIO()
    with tarfile.open(fileobj=data, mode="w:gz") as package:
        folder = tarfile.TarInfo("Helpers")
        folder.type = tarfile.DIRTYPE
        package.addfile(folder)
        for name in ("bootstrap.py", "run.py", "Helpers/tool", "dotcharm/__init__.py", "Resources/version"):
            info = tarfile.TarInfo(name)
            value = version if name == "Resources/version" else b"fixture"
            info.size = len(value)
            info.mode = 0o7777
            package.addfile(info, BytesIO(value))
        if extra:
            info = tarfile.TarInfo(extra[0])
            info.type = extra[1]
            if info.islnk() or info.issym():
                info.linkname = "run.py"
            package.addfile(info)
    return data.getvalue()


def release(data, version="0.10.2", **flags):
    tag = "linux-v" + version
    asset = dict(name=ASSET, browser_download_url=BASE + tag + "/" + ASSET,
                 digest="sha256:" + sha256(data).hexdigest())
    return dict(tag_name=tag, assets=[asset], draft=False, prerelease=False) | flags


class Bootstrap(unittest.TestCase):
    def setUp(self):
        self.home = Path(self.enterContext(TemporaryDirectory())) / "test home"
        self.home.mkdir()
        self.enterContext(patch.dict(os.environ, HOME=str(self.home)))
        self.enterContext(patch("bootstrap.check_host"))
        self.enterContext(patch("builtins.print"))
        self.root = self.home / ".local/share/dot-charm"
        self.body = archive()
        self.releases = [release(self.body)]
        self.open = self.enterContext(patch("bootstrap.build_opener")).return_value.open
        self.open.side_effect = self.fetch
        self.install = self.enterContext(patch("bootstrap.activate"))
        self.install.return_value = 0

    def fetch(self, url, timeout):
        self.assertGreater(timeout, 0)
        if url == API:
            return BytesIO(json.dumps(self.releases).encode())
        self.assertEqual(url, BASE + "linux-v0.10.2/" + ASSET)
        return BytesIO(self.body)

    def current(self, version):
        old = bootstrap.destination() / ("build-" + "a" * 32)
        (old / "Resources").mkdir(parents=True)
        (old / "Resources/version").write_bytes(version)
        (self.root / "current").symlink_to(old.name)
        return old

    def test_stable_linux_only_numeric_latest_and_handoff(self):
        self.releases.extend([release(b"", "0.9.9"), release(b"", "1.0.0", prerelease=True),
                              release(b"", "2.0.0", draft=True), release(b"", tag_name="mac-v3.0.0")])
        moved = self.root / ("build-" + "b" * 32)

        def publish(command):
            bundle = Path(command[3]).parent
            self.assertEqual(command, ["/usr/bin/python3", "-I", "-B", str(bundle / "run.py"),
                                       "_install", "0.10.2"])
            self.assertEqual(bundle.parent.parent, self.root)
            self.assertEqual(bundle.name, "bundle")
            for name in ("run.py", "bootstrap.py", "Helpers/tool", "Resources/version", "dotcharm/__init__.py"):
                self.assertEqual(stat.S_IMODE((bundle / name).stat().st_mode),
                                 0o700 if name == "Helpers/tool" else 0o600)
            self.assertEqual(stat.S_IMODE(bundle.parent.stat().st_mode), 0o700)
            bundle.rename(moved)
            return self.install.return_value

        self.install.side_effect = publish
        self.assertEqual(bootstrap.run([]), 0)
        self.assertEqual(self.open.call_count, 2)
        self.assertEqual(list(self.root.iterdir()), [moved])

    def test_same_version_and_interrupted_recovery(self):
        self.current(b"0.10.2\n")
        self.assertEqual(bootstrap.run([]), 0)
        self.assertEqual(bootstrap.run(["update"]), 3)
        self.assertEqual(self.open.call_count, 2)
        self.install.assert_not_called()
        (self.root / "pending").touch()
        self.assertEqual(bootstrap.run(["update"]), 0)
        self.assertEqual(self.install.call_args.args[0][-3:], ["_install", "0.10.2", "update"])

    def test_desktop_requires_the_confirmed_version_and_asset(self):
        old = self.current(b"0.9.1\n")
        digest = sha256(self.body).hexdigest()
        for expected in (["0.10.1", digest], ["0.10.2", "0" * 64]):
            self.assertEqual(bootstrap.run(["update", *expected]), 4)
            self.assertTrue(all(call.args[0] == API for call in self.open.call_args_list))
            self.install.assert_not_called()
            self.assertEqual((self.root / "current").resolve(), old.resolve())
        self.assertEqual(bootstrap.run(["update", "0.10.2", digest]), 0)
        self.assertEqual(self.install.call_args.args[0][-3:], ["_install", "0.10.2", "update"])

    def test_desktop_can_confirm_recovery_of_the_selected_version(self):
        selected = self.current(b"0.10.2\n").resolve()
        files = Installation(Layout(selected, self.home.resolve(), self.home / ".config"))
        files.bind(True)
        self.assertIsNone(files.check_update())
        files.pending.write_text(json.dumps(["build-" + "b" * 32, selected.name, True]))
        offer = files.check_update()
        self.assertEqual(offer, ("0.10.2", sha256(self.body).hexdigest()))
        self.install.assert_not_called()
        self.assertEqual(bootstrap.run(["update", *offer]), 0)
        self.assertEqual(self.install.call_args.args[0][-3:], ["_install", "0.10.2", "update"])
        files.pending.unlink()
        self.assertIsNone(files.check_update())
        self.assertEqual(bootstrap.run(["update", *offer]), 3)
        self.install.assert_called_once()

    def test_interrupted_first_install_requires_the_installer(self):
        selected = self.current(b"0.10.2\n").resolve()
        files = Installation(Layout(selected, self.home.resolve(), self.home / ".config"))
        files.bind(True)
        files.pending.write_text(json.dumps([None, selected.name, False]))
        with self.assertRaisesRegex(Error, "macFailed"):
            files.check_update()
        self.assertEqual(files.active(), selected)
        self.assertTrue(files.pending.is_file())
        self.install.assert_not_called()

    def test_failed_update_preserves_old_install_and_exit_code(self):
        old = self.current(b"0.9.1\n")
        self.install.return_value = 7
        self.assertEqual(bootstrap.run(["update"]), 7)
        self.assertEqual((self.root / "current").resolve(), old.resolve())
        self.assertEqual((old / "Resources/version").read_bytes(), b"0.9.1\n")
        self.assertEqual({p.name for p in self.root.iterdir()}, {old.name, "current"})

    def test_no_downgrade_or_unverified_local_version(self):
        old = self.current(b"0.11.0\n")
        with self.assertRaisesRegex(bootstrap.Error, "downgrade"):
            bootstrap.run(["update"])
        (old / "Resources/version").write_bytes(b"0.1.0\r\n")
        with self.assertRaisesRegex(bootstrap.Error, "version"):
            bootstrap.run([])
        self.install.assert_not_called()

    def test_initial_preview_only_until_stable(self):
        preview = release(self.body, "0.1.0", prerelease=True)
        other = release(b"", "0.2.0", prerelease=True)
        self.releases = [other, preview]
        self.assertEqual(bootstrap.latest(), ("0.1.0", BASE + "linux-v0.1.0/" + ASSET,
                                              sha256(self.body).hexdigest()))
        self.current(b"0.1.0\n")
        self.assertEqual(bootstrap.run(["update"]), 3)
        self.releases.append(release(self.body))
        self.assertEqual(bootstrap.run(["update"]), 0)
        self.assertEqual(self.install.call_args.args[0][-2:], ["0.10.2", "update"])
        self.releases = [release(b"", "0.0.9"), preview]
        self.assertEqual(bootstrap.latest()[0], "0.0.9")
        self.releases = [preview, release(b"", assets=[])]
        with self.assertRaises(bootstrap.Error):
            bootstrap.latest()

    def test_desktop_offers_only_newer_stable_releases_to_the_preview(self):
        old = self.current(b"0.1.0\n").resolve()
        files = Installation(Layout(old, self.home.resolve(), self.home / ".config"))
        files.bind(True)
        self.releases = [release(b"", "0.1.0", prerelease=True), release(b"", "0.3.0", prerelease=True)]
        self.assertIsNone(files.check_update())
        self.releases.append(release(b"", "0.0.9"))
        self.assertIsNone(files.check_update())
        self.releases.append(release(self.body, "0.1.1"))
        self.assertEqual(files.check_update(), ("0.1.1", sha256(self.body).hexdigest()))
        self.assertTrue(all(call.args[0] == API for call in self.open.call_args_list))
        self.install.assert_not_called()

    def test_preview_draft_duplicates_and_invalid_flags_are_rejected(self):
        preview = release(self.body, "0.1.0", prerelease=True)
        for entries in ([preview | {"draft": True}], [preview | {"prerelease": 1}],
                        [preview | {"draft": None}], [preview, preview],
                        [preview, release(b"", "0.1.0")], [preview | {"assets": []}]):
            self.releases = entries
            with self.assertRaises(bootstrap.Error):
                bootstrap.run([])
        self.install.assert_not_called()

    def test_missing_linux_release(self):
        self.releases = [release(b"", tag_name="mac-v1.2.3"), release(b"", prerelease=True)]
        with self.assertRaisesRegex(bootstrap.Error, "No installable.*Linux"):
            bootstrap.run([])
        self.assertFalse(self.root.exists())
        self.install.assert_not_called()

    def test_latest_asset_must_be_unique_official_and_verified(self):
        asset = self.releases[0]["assets"][0]
        for assets in ([], [asset, asset], [asset | {"browser_download_url": "https://example.org/"}],
                       [asset | {"digest": None}], [asset | {"digest": "sha256:bad"}]):
            self.releases = [release(self.body, assets=assets), release(b"", "0.1.0")]
            with self.assertRaises(bootstrap.Error):
                bootstrap.run([])
        self.assertTrue(all(c.args[0] == API for c in self.open.call_args_list))
        self.install.assert_not_called()

    def test_tampered_download_or_wrong_embedded_version(self):
        self.body += b"modified"
        with self.assertRaisesRegex(bootstrap.Error, "checksum"):
            bootstrap.run([])
        self.body = archive(version=b"0.10.1\n")
        self.releases = [release(self.body)]
        with self.assertRaisesRegex(bootstrap.Error, "version"):
            bootstrap.run([])
        self.assertFalse(list(self.root.iterdir()))
        self.install.assert_not_called()

    def test_reject_archive_paths_links_and_special_entries(self):
        cases = [(name, tarfile.REGTYPE) for name in
                 ("./run.py", "/run.py", "Helpers/../../escape", "Resources//file", "extra", "run.py")]
        cases += [("Helpers/other", kind) for kind in (tarfile.SYMTYPE, tarfile.LNKTYPE, tarfile.FIFOTYPE)]
        for case in cases:
            with self.subTest(case=case):
                self.body = archive(case)
                self.releases = [release(self.body)]
                with self.assertRaises(bootstrap.Error):
                    bootstrap.run([])
                self.assertFalse(list(self.root.iterdir()))
        self.install.assert_not_called()

    def test_limits_and_redirects(self):
        for limit in ("MAX_DOWNLOAD", "MAX_EXPANDED", "MAX_ENTRIES"):
            with patch.object(bootstrap, limit, 1), self.assertRaises(bootstrap.Error):
                bootstrap.run([])
        for url in ("http://release-assets.githubusercontent.com/a", "https://example.org/"):
            with self.assertRaises(bootstrap.Error):
                bootstrap.ReleaseRedirects().redirect_request(Request(BASE), None, 302, "", {}, url)
        self.install.assert_not_called()

    def test_private_group_parents_and_exact_correction(self):
        parent = self.home / ".local"
        parent.mkdir()
        parent.chmod(0o775)
        with patch("bootstrap.private_group", return_value=False), self.assertRaises(bootstrap.Error) as exc:
            bootstrap.destination()
        self.assertIn(f"from {parent} (chmod go-w)", str(exc.exception))
        with patch("bootstrap.private_group", return_value=True):
            self.assertEqual(bootstrap.destination(), self.root)
            self.root.chmod(0o775)
            with self.assertRaisesRegex(bootstrap.Error, "0700"):
                bootstrap.destination()

    def test_reject_linked_root_or_outside_current(self):
        self.root.parent.mkdir(parents=True)
        self.root.symlink_to(self.home)
        with self.assertRaises(bootstrap.Error):
            bootstrap.run([])
        self.root.unlink()
        self.root.mkdir(mode=0o700)
        (self.root / "current").symlink_to("../another")
        with self.assertRaises(bootstrap.Error):
            bootstrap.run([])
        self.open.assert_not_called()


class Hosts(unittest.TestCase):
    def test_distribution_architecture_interpreter_and_user(self):
        release = self.enterContext(patch("platform.freedesktop_os_release"))
        self.enterContext(patch("sys.platform", "linux"))
        self.enterContext(patch("sys.version_info", (3, 12)))
        self.enterContext(patch("os.getuid", return_value=1000))
        self.enterContext(patch("os.geteuid", return_value=1000))
        self.enterContext(patch("platform.machine", return_value="x86_64"))
        for system, version in (("ubuntu", "24.04"), ("ubuntu", "26.04"), ("debian", "13"),
                                ("linuxmint", "22"), ("linuxmint", "22.2")):
            release.return_value = dict(ID=system, VERSION_ID=version, ID_LIKE="ubuntu debian")
            bootstrap.check_host()
        for system, version in (("ubuntu", "22.04"), ("debian", "12"), ("linuxmint", "22")):
            release.return_value = dict(ID=system, VERSION_ID=version, ID_LIKE="debian")
            with self.assertRaises(bootstrap.Error):
                bootstrap.check_host()
        release.return_value = dict(ID="ubuntu", VERSION_ID="24.04")
        for change in (patch("platform.machine", return_value="aarch64"), patch("sys.version_info", (3, 11)),
                       patch("os.getuid", return_value=0), patch("sys.platform", "darwin")):
            with change, self.assertRaises(bootstrap.Error):
                bootstrap.check_host()

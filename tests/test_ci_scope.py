"""Verify that only isolated known edits can narrow the required job."""
from itertools import combinations
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools import ci_scope as scope


class CheckSelection(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "event.json"
        self.base, self.head, self.merge = "a" * 40, "b" * 40, "c" * 40
        self.env = dict(GITHUB_EVENT_NAME="pull_request", GITHUB_EVENT_PATH=str(self.path),
                        GITHUB_SHA=self.merge)
        self.parents = f"{self.merge} {self.base} {self.head}\n".encode()
        self.event()
        self.changed = self.raw(b"tools/review.py")

    def event(self, count=1):
        pr = dict(base=dict(sha=self.base), head=dict(sha=self.head), changed_files=count)
        self.path.write_text(json.dumps(dict(pull_request=pr)))

    @staticmethod
    def raw(name):
        return b":100644 100644 1234567 abcdef0 M\x00" + name + b"\x00"

    def choice(self):
        with patch.object(scope, "git", side_effect=[self.parents, self.changed]):
            return scope.select(self.env)

    def test_review_only(self):
        paths = [b"tools/review.py", b"tests/test_review.py", b".github/workflows/review.yml",
                 b".github/workflows/review-request.yml"]
        for name in paths:
            self.changed = self.raw(name)
            self.assertEqual(self.choice(), "review")
        self.event(len(paths))
        self.changed = b"".join(map(self.raw, paths))
        self.assertEqual(self.choice(), "review")

    def test_linux_presentation(self):
        paths = [b"linux/dotcharm/i18n/en.json", b"linux/dotcharm/i18n/zh-Hant.json",
                 b"linux/dotcharm/desktop/app.py", b"linux/dotcharm/desktop/style.css",
                 b"linux/tests/test_desktop_setup.py", b"linux/tests/test_i18n.py"]
        for path in paths:
            self.changed = self.raw(path)
            self.assertEqual(self.choice(), "presentation")
        self.event(len(paths))
        self.changed = b"".join(map(self.raw, paths))
        self.assertEqual(self.choice(), "presentation")

    def test_linux_boundaries(self):
        for path in (b"src/main.cpp", b"mac/Resources/en.lproj/Localizable.strings",
                     b"assets/readme/icon.svg", b"linux/run.py", b"linux/build.sh", b"linux/archive.py",
                     b"linux/dotcharm/host/installation.py", b"linux/dotcharm/service/session.py",
                     b"linux/dotcharm/cli/setup.py", b"linux/dotcharm/i18n/__init__.py",
                     b"linux/dotcharm/desktop/new.py", b"linux/dotcharm/desktop/app.py\n",
                     b"linux/tests/test_boundaries.py", b"linux/check-desktop.sh",
                     b".github/workflows/checks.yml", b"tools/verify.py", b"tools/review.py",
                     b"README.md", b"docs/linux.md"):
            self.event(2)
            self.changed = self.raw(b"linux/dotcharm/i18n/en.json") + self.raw(path)
            self.assertEqual(self.choice(), "full", path)

    def test_unverified_changes(self):
        for path in (b"linux/dotcharm/desktop/setup.py", b"docs/linux.md"):
            with self.subTest(path=path):
                self.check_unverified_changes(path)

    def check_unverified_changes(self, path):
        self.event()
        raw = self.raw(path)
        for edit in (raw.replace(b" M", b" R100"), raw.replace(b" M", b" A"),
                     raw.replace(b" M", b" D"), raw.replace(b"100644 ", b"100755 ", 1),
                     raw.replace(b"100644", b"120000"), raw[:-1]):
            self.changed = edit
            self.assertEqual(self.choice(), "full")
        self.event(2)
        for edit in (raw + raw, raw.replace(b" M", b" D") +
                     self.raw(b"linux/dotcharm/desktop/dot.py").replace(b" M", b" A")):
            self.changed = edit
            self.assertEqual(self.choice(), "full")
        self.event()
        self.changed = raw
        with patch.object(scope, "git", side_effect=[self.parents, subprocess.TimeoutExpired("git", 15)]):
            self.assertEqual(scope.select(self.env), "full")
        with patch.dict(self.env, GITHUB_EVENT_NAME="workflow_dispatch"):
            self.assertEqual(self.choice(), "full")

    def test_mixed_or_unrecognized(self):
        for name in [b"src/main.cpp", b"include/voice.h", b"requirements.txt", b"platformio.ini",
                     b".github/workflows/checks.yml", b"tools/verify.py", b"tools/review_config.py",
                     b"tools/ci_scope.py", b"tests/test_ci_scope.py", b"tools/review.py\n", b"new.md"]:
            self.event()
            self.changed = self.raw(name)
            self.assertEqual(self.choice(), "full")
            self.event(2)
            self.changed += self.raw(b"tools/review.py")
            self.assertEqual(self.choice(), "full")

    def test_guide_edits(self):
        guides = (b"README.md", b"docs/linux.md", b"linux/README.md")
        for count in range(1, len(guides) + 1):
            self.event(count)
            for paths in combinations(guides, count):
                self.changed = b"".join(map(self.raw, paths))
                self.assertEqual(self.choice(), "guides", paths)

    def test_guide_boundaries(self):
        for path in (b"docs/guide.md", b"docs/development.md", b"mac/README.md", b"docs/linux.md\n",
                     b"assets/readme/icon.svg", b"install.sh", b"src/main.cpp", b"tools/review.py",
                     b".github/workflows/checks.yml", b"linux/dotcharm/desktop/app.py"):
            self.event(2)
            self.changed = self.raw(b"README.md") + self.raw(path)
            self.assertEqual(self.choice(), "full", path)
        self.event(2)
        self.changed = (self.raw(b"README.md").replace(b" M", b" D") +
                        self.raw(b"docs/linux.md").replace(b" M", b" A"))
        self.assertEqual(self.choice(), "full")
        self.event(3)
        self.changed = self.raw(b"README.md") + self.raw(b"docs/linux.md")
        self.assertEqual(self.choice(), "full")

    def test_missing_or_ambiguous_diff(self):
        for count in [0, 2, True, None, "1"]:
            self.event(count)
            self.assertEqual(self.choice(), "full")
        self.event()
        raw = self.changed
        for edit in [b"", raw[:-1], raw.replace(b" M", b" R100"), raw.replace(b"100644", b"120000"),
                     raw.replace(b" M", b" D"), raw.replace(b" M", b" A"), raw + raw]:
            self.changed = edit
            self.assertEqual(self.choice(), "full")
        self.changed = raw
        self.parents = self.parents.replace(self.head.encode(), self.base.encode())
        self.assertEqual(self.choice(), "full")
        with patch.object(scope, "git", side_effect=subprocess.CalledProcessError(1, "git")):
            self.assertEqual(scope.select(self.env), "full")
        self.path.write_text("{}")
        self.assertEqual(scope.select(self.env), "full")
        self.path.write_text("incomplete")
        self.assertEqual(scope.select(self.env), "full")
        self.path.unlink()
        self.assertEqual(scope.select(self.env), "full")
        self.event()
        self.env["GITHUB_EVENT_NAME"] = "workflow_dispatch"
        self.assertEqual(self.choice(), "full")

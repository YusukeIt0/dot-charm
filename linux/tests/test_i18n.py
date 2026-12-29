import json
import os
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from dotcharm.i18n import catalog, default_language
from dotcharm.paths import Layout
from dotcharm.protocol import LANGUAGES, Error


class Languages(unittest.TestCase):
    def test_first_preference_and_chinese_script(self):
        cases = {"ja_JP.UTF-8": "ja", "de_CH": "de", "zh_TW": "zh-Hant",
                 "zh-HK": "zh-Hant", "zh_MO": "zh-Hant", "zh-SG": "zh-Hans",
                 "zh-Hans-TW": "zh-Hans", "zh_Hant_CN": "zh-Hant",
                 "C.UTF-8": "en", "pt_BR:ja": "en", "it:fr": "it"}
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(default_language(), "en")
            for value, expected in cases.items():
                os.environ["LANG"] = value
                self.assertEqual(default_language(), expected, value)
            for key, code in (("LC_MESSAGES", "es"), ("LC_ALL", "fr"), ("LANGUAGE", "ko")):
                os.environ[key] = code
                self.assertEqual(default_language(), code)

    def test_linux_overrides_are_complete_before_shared_labels_are_merged(self):
        # A missing override can still yield a complete catalog with Mac wording.
        folder = Path(__file__).resolve().parents[1] / "dotcharm/i18n"
        expected = json.loads((folder / "en.json").read_text(encoding="utf-8"))
        for language in LANGUAGES:
            with self.subTest(language=language):
                overlay = json.loads((folder / f"{language}.json").read_text(encoding="utf-8"))
                self.assertEqual(overlay.keys(), expected.keys())
                for key in ("macApp", "macUpdate"):
                    self.assertIn("Linux", overlay[key])

    def test_all_nine_catalogs_share_the_original_prompts(self):
        root = Path(__file__).resolve().parents[1]
        layout = Layout(root, root, root)
        english = catalog(layout, "en")
        self.assertEqual(len(LANGUAGES), 9)
        self.assertEqual(catalog(layout, "../"), english)
        for lang in LANGUAGES:
            with self.subTest(language=lang):
                labels = catalog(layout, lang)
                self.assertEqual(labels.keys(), english.keys())
                self.assertTrue(all(labels.values()))
                self.assertNotRegex("\n".join(labels.values()), r"Mac(?!hines)|Finder|Keychain")
                for key, lines in (("dotIDGuide", 3), ("dotKeyGuide", 6),
                                   ("dotPlugin", 6), ("watchWiFiGuide", 4)):
                    self.assertEqual(len(labels[key].splitlines()), lines)
                original = root.parent / "mac/Resources" / f"{lang}.lproj/Localizable.strings"
                shared = dict(json.loads("[" + line[:-1].replace(" = ", ",", 1) + "]")
                              for line in original.read_text(encoding="utf-8").splitlines())
                for key in ("dotPrompt", "resultPending", "resultUnknown"):
                    self.assertEqual(labels[key], shared[key])
                self.assertNotEqual(labels["serverIntro"], labels["keyIntro"])
                self.assertIn("Tailscale", labels["permissionHelp"])
                self.assertIn("USB", labels["usbPermission"])
                self.assertIn("Machines", labels["signatureHelp"])

    def test_bundled_resources_and_cache_isolation(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            layout = Layout(root, root, root)
            target = layout.resources / "ja.lproj/Localizable.strings"
            target.parent.mkdir(parents=True)
            source = Path(__file__).resolve().parents[2] / "mac/Resources/ja.lproj/Localizable.strings"
            shutil.copyfile(source, target)
            catalog(layout, "ja")["connected"] = "changed"
            self.assertEqual(catalog(layout, "ja")["connected"], "Dotに接続済み")
            with self.assertRaises(Error):
                catalog(layout, "de")

"""The two UIs must never depend on each other or on helper implementations."""
import ast
from graphlib import TopologicalSorter
from importlib.util import resolve_name
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from dotcharm.paths import Layout

PACKAGE = Path(__file__).resolve().parents[1] / "dotcharm"


def imports(path, module):
    package = module if path.name == "__init__.py" else module.rpartition(".")[0]
    for node in ast.walk(ast.parse(path.read_text())):
        if isinstance(node, ast.Import):
            yield from (item.name for item in node.names)
        elif isinstance(node, ast.ImportFrom):
            base = resolve_name("." * node.level + (node.module or ""), package)
            yield base
            yield from (base + "." + item.name for item in node.names)


class Boundaries(unittest.TestCase):
    def test_layers(self):
        common = {"paths", "protocol", "i18n"}
        allowed = {
            "cli": {"client"}, "desktop": {"client"}, "client": set(),
            "core": set(), "host": {"core"}, "service": {"host", "core"},
            **{name: set() for name in common},
        }
        modules = {".".join(("dotcharm", *path.relative_to(PACKAGE).with_suffix("").parts))
                   .removesuffix(".__init__"): path for path in PACKAGE.rglob("*.py")}
        graph = TopologicalSorter()
        for name, path in modules.items():
            layer = name.split(".")[1] if "." in name else None
            if layer:
                self.assertIn(layer, allowed, name)
            for dep in imports(path, name):
                if dep.split(".")[0] == "gi":
                    self.assertEqual(layer, "desktop", name)
                if dep not in modules or dep == name:
                    continue
                graph.add(name, dep)
                if dep != "dotcharm":
                    self.assertIn(dep.split(".")[1], common | {layer} | allowed.get(layer, set()),
                                  f"{name} imports {dep}")
        graph.prepare()  # cycles raise CycleError


class HostLayout(unittest.TestCase):
    def test_private_shared_root(self):
        with TemporaryDirectory() as tmp, patch.dict(os.environ, {"HOME": tmp}, clear=True):
            root = Path(tmp)
            self.assertEqual(Layout.current().root, root / ".config" / "Dot charm")
            os.environ.update(XDG_CONFIG_HOME=str(root / "other"), TS_AUTHKEY="fixture")
            layout = Layout.current()
            layout.prepare()
            self.assertEqual(layout.root, root / "other" / "Dot charm")
            self.assertEqual(layout.root.stat().st_mode & 0o777, 0o700)
            self.assertEqual(layout.helper_env(), {"HOME": tmp, "PATH": "/usr/bin:/bin",
                                                   "XDG_CONFIG_HOME": str(root / "other")})
            self.assertEqual(layout.helper("watch"), layout.bundle / "Helpers/charm-watch")
            with self.assertRaises(ValueError):
                layout.helper("../other")
            layout.root.chmod(0o755)
            with self.assertRaises(PermissionError):
                layout.prepare()
            layout.root.rmdir()
            layout.root.symlink_to(root)
            with self.assertRaises(PermissionError):
                layout.prepare()

    def test_unsafe_locations(self):
        with patch.dict(os.environ, {"HOME": "/tmp", "XDG_CONFIG_HOME": "relative"}):
            with self.assertRaises(ValueError):
                Layout.current()
            os.environ["XDG_CONFIG_HOME"] = "/" + "a" * 95
            with self.assertRaises(ValueError):
                Layout.current().prepare()

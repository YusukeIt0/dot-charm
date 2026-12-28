#!/bin/bash
# Run only on a disposable session bus, display and configuration root.
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export HOME="$tmp" XDG_RUNTIME_DIR="$tmp/run" XDG_CONFIG_HOME="$tmp/config"
export GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 PYTHONDONTWRITEBYTECODE=1
mkdir -m 700 "$XDG_RUNTIME_DIR"
dbus-run-session -- xvfb-run -a /usr/bin/python3 -c '
import unittest
from dotcharm.desktop import app
suite = unittest.defaultTestLoader.discover("tests", "test_desktop*.py")
result = unittest.TextTestRunner().run(suite)
if not result.wasSuccessful() or result.skipped or not result.testsRun:
    raise SystemExit(1)
'
CHARM_TEST_HOME="$tmp" dbus-run-session -- xvfb-run -a /usr/bin/python3 tests/desktop_lifecycle.py

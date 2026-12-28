"""Exercise the service with a transient unit on a disposable GitHub runner."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import time
from uuid import uuid4

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from dotcharm.client import Client
from dotcharm.host.secrets import credential_name
from dotcharm.paths import Layout
from dotcharm.protocol import Error


def exercise(home):
    uid = os.getuid()
    name = credential_name(uid)
    unit = "dot-charm-test-" + uuid4().hex + ".service"
    config = home / ".config"
    bundle = home / "app"
    shutil.copytree(ROOT / "dotcharm", bundle / "dotcharm")
    shutil.copyfile(ROOT / "run.py", bundle / "run.py")
    (bundle / "server").touch()
    layout = Layout(bundle, home, config)
    layout.prepare()
    client = Client(layout)
    # A generated, offline fixture. No external sign-in or hardware.
    slot = uuid4().hex
    pair = dict(tunnelID="tunnel_" + uuid4().hex, apiKey="sk-" + uuid4().hex)
    sealed = home / "fixture.cred"
    payload = json.dumps(dict(slot=slot, pair=pair)).encode()
    encrypted = subprocess.run(["sudo", "-n", "systemd-creds", "encrypt", "--with-key=host",
                                "--name=" + name, "-", "-"], input=payload, stdout=subprocess.PIPE,
                               check=True, timeout=20)
    sealed.write_bytes(encrypted.stdout)

    def ready():
        for _ in range(100):
            try:
                state = client.request("status", launch=False)
            except Error as exc:
                if str(exc) != "closed":
                    raise
                time.sleep(0.1)
                continue
            saved = json.loads((layout.root / "session.json").read_bytes())
            if state["server"] and state["saved"] and not state["error"] and saved["slot"] == slot:
                return state
            raise RuntimeError("The host credential was not enrolled")
        raise RuntimeError("The service did not start")

    subprocess.run(["sudo", "-n", "systemd-run", "--unit=" + unit, "--uid=" + str(uid),
                    "--collect", "--property=Type=exec", "--property=RuntimeMaxSec=90",
                    "--property=NoNewPrivileges=yes", "--property=UMask=0077",
                    f"--property=LoadCredentialEncrypted={name}:{sealed}",
                    f"--setenv=HOME={home}", f"--setenv=XDG_CONFIG_HOME={config}",
                    "/usr/bin/python3", "-I", "-B", bundle / "run.py", "_service"],
                   check=True, timeout=25)
    try:
        ready()
        client.request("language", language="ja", launch=False)
        client.request("stop", launch=False)
        subprocess.run(["sudo", "-n", "systemctl", "restart", unit], check=True, timeout=30)
        state = ready()
        if not state["stopped"] or state["language"] != "ja":
            raise RuntimeError("User preferences lost on restart")
        print("The user service reloaded its encrypted credential, language and stop preference")
    finally:
        subprocess.run(["sudo", "-n", "systemctl", "stop", unit], check=True, timeout=30)


if __name__ == "__main__":
    if (os.environ.get("GITHUB_ACTIONS") != "true" or os.environ.get("CHARM_RUNNER") != "github-hosted"
            or sys.platform != "linux" or os.getuid() == 0):
        raise SystemExit("Reserved for disposable GitHub-hosted Linux runners")
    os.umask(0o077)
    with TemporaryDirectory() as folder:
        exercise(Path(folder))

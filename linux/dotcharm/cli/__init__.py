"""Terminal controls for the Linux companion. Never echo arguments or errors."""
import getpass
import sys

from ..i18n import catalog, default_language
from ..protocol import Error, LANGUAGES, valid_id
from .setup import LOGIN, UPDATING, confirm, login, save, setup as wizard, terminal, usb, wait

HELP = """Usage: dot-charm COMMAND

  setup                  Set up or resume in an interactive terminal
  status                 Show connection, watch and setup state
  connect | resume       Connect to Tailscale or resume a stopped session
  login | refresh        Show the private sign-in link or check permissions
  stop | cancel          Stop reconnection or cancel network setup
  usb [detect|cancel]    Check, install or restore a watch with confirmation
  dot [save|id|prompt]   Connect, save credentials, view your ID or show the request
  pet                    Check for a changed Pet
  update-watch           Confirm and install a wireless watch update
  language TAG           Choose """ + ", ".join(LANGUAGES) + """
  server ACTION          enable, disable, start, stop or save credentials
  update                 Check for and install a Linux app update
  uninstall              Remove the Linux app and keep your data
  quit                   Quit without changing the reconnection setting

Use a private terminal for setup, login and credentials. Never pass keys as arguments.
Server configuration and key changes may require administrator approval."""


def _error(code, labels):
    messages = {"unsupported": "This command is unavailable in this installation.",
                "permission": "Permission denied. Check the requested administrator approval.",
                "settings": "Could not load the saved settings. Check the installed version."}
    if code in messages:
        print(messages[code], file=sys.stderr)
        return
    key = {"credentials": "dotBadKey", "storage": "dotReadError", "service": "serviceError",
           "pairing": "nextUSB", "confirm": "continueSetup", "expired": "watchUnconfirmed"}.get(code, code)
    print(labels.get(key, labels["serviceError"]), file=sys.stderr)


def _status(status, labels):
    stage = "stopped" if status["stopped"] else status["state"]
    suffix = f" {status['percent']}%" if stage == "preparing" else ""
    print("Dot charm", "·", "server" if status["server"] else "desktop", "·", status["language"])
    print("Tailscale", labels[stage] + suffix)
    dot = {"starting": "dotStarting", "waiting": "dotWaiting", "failed": "dotFailed",
           "keyRejected": "keyRejected", "enableVoice": "enableVoice"}.get(status["dot"], "notConnected")
    if stage == "ready" and status["dot"] == "confirmed":
        dot = "connected"
    print("Dot", labels[dot])
    contact = {"unknown": "watchUnknown", "recent": "watchSeen", "silent": "watchSilent"}
    print("StopWatch", labels[status["watchUpdate"] or contact[status["watch"]]])
    if status["usb"] != "unplugged":
        print("USB", labels[status["usb"]])
    if status["sync"] != "confirm":
        print("Pet", labels["sync" + status["sync"].capitalize()])
    if status["error"] == "storage" and status["server"]:
        print("Check the system credential. To replace it, run dot-charm server save.", file=sys.stderr)
    elif status["error"]:
        _error(status["error"], labels)
    if stage in LOGIN:
        print("→ dot-charm login")
    elif stage == "stopped":
        print("→ dot-charm resume")
    elif stage == "idle" or (stage == "ready" and status["dot"] in
                             ("idle", "plugin", "failed", "enableVoice", "keyRejected")):
        print("→ dot-charm setup")
    elif status["offer"]:
        print("→ dot-charm update-watch")


def _run(client, argv, labels):
    if any(not part or " " in part for part in argv):
        print(HELP, file=sys.stderr)
        return 2
    command = " ".join(argv)
    if len(argv) == 2 and argv[0] == "server" and argv[1] in ("enable", "disable", "start", "stop"):
        client.server(argv[1])
        return 0
    if command in ("update", "uninstall"):
        if command == "uninstall" and not confirm(labels["removeDetails"]):
            raise Error("cancel")
        result = client.maintain(command)
        if result == "current":
            print(labels["macCurrent"])
        if result == "removed":
            print("Removed Dot charm. Settings and watch data were kept.")
        return 0
    if command == "quit":
        client.request("quit")
        return 0
    if command in ("setup", "login", "dot save", "dot id", "server save", "usb", "pet", "update-watch"):
        terminal()
    if command in ("status", "connect", "resume", "refresh", "stop", "cancel", "dot"):
        op = {"resume": "connect", "dot": "dot-connect"}.get(command, command)
        status = client.request(op)
    elif len(argv) == 2 and argv[0] == "language" and argv[1] in LANGUAGES:
        status = client.request("language", language=argv[1])
    elif command in ("usb detect", "usb cancel"):
        status = client.request("usb", action="cancel-all" if command == "usb cancel" else "detect")
        print(catalog(client.layout, status["language"])[status["usb"]])
        return 0
    elif command in ("setup", "login", "usb", "dot save", "server save", "dot id",
                     "dot prompt", "pet", "update-watch"):
        try:
            status = client.request("status")
        except Error as exc:
            if command != "server save" or str(exc) != "service":
                raise
            # A missing encrypted file can prevent systemd from starting
            # the unit. Only this confirmed path can repair it offline.
            status = client.server_recovery()
    else:
        print(HELP, file=sys.stderr)
        return 2
    labels.update(catalog(client.layout, status["language"]))
    if command == "setup":
        return wizard(client, status, labels)
    if command == "login":
        login(client, labels)
        return 0
    if command == "usb":
        result = usb(client, labels)
        return 0 if result["usb"] in ("installed", "current", "restored") else 1
    if command == "dot prompt":
        print(labels["dotPrompt"])
        return 0
    if command == "dot id":
        tunnel = client.request("dot-id")["tunnelID"]
        if not valid_id(tunnel):
            raise Error("credentials")
        print(tunnel)
        return 0
    if command in ("dot save", "server save"):
        if command == "server save" and not status["server"]:
            raise Error("unsupported")
        status = save(client, status, labels)
    if command == "pet":
        if not confirm(labels["syncFirst"] + "\n" + labels["syncPet"]):
            raise Error("cancel")
        # The Dot helper keeps the request open for five minutes.
        status = wait(client, client.request("refresh-pet"), "sync", ("checking",), labels, 310)
        _status(status, labels)
        return 0 if status["sync"] in ("waiting", "done", "same") else 1
    if command == "update-watch":
        if not status["offer"] or status["watch"] != "recent":
            raise Error("expired")
        if not confirm(labels["watchInfo"] + "\n" + labels["watchConfirm"]):
            raise Error("cancel")
        started = client.request("install-watch", offer=status["offer"])
        status = wait(client, started, "watchUpdate", UPDATING, labels, 600)
        _status(status, labels)
        return 0 if status["watchUpdate"] in ("watchUpdated", "watchCurrent") else 1
    _status(status, labels)
    return 0


def main(client, argv):
    if not argv or argv in (["-h"], ["--help"], ["help"]):
        print(HELP)
        return 0
    try:
        labels = catalog(client.layout, default_language())
    except Error:
        print("Could not load Dot charm translations.", file=sys.stderr)
        return 1
    try:
        return _run(client, argv, labels)
    except Error as exc:
        _error(str(exc), labels)
    except (KeyboardInterrupt, EOFError):
        print(labels["cancel"], file=sys.stderr)
        return 130
    except getpass.GetPassWarning:
        _error("ttyRequired", labels)
    except (OSError, ValueError, TypeError, KeyError):
        _error("service", labels)
    return 1

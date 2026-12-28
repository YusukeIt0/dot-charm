"""Interactive views of the same session that the desktop controls."""
import getpass
import sys
import time
import warnings

from ..protocol import Error, valid_id, validate

LOGIN = ("signin", "permission", "approval", "signature")
USB_BUSY = ("inspecting", "writing", "restoring")
UPDATING = ("watchConnecting", "watchUpdating", "watchRestarting")


def terminal():
    if not (sys.stdin.isatty() and sys.stdout.isatty()):
        raise Error("ttyRequired")


def confirm(question):
    terminal()
    return input(question + " [y/N] ").strip().lower() in ("y", "yes")


def login(client, labels):
    terminal()
    status = client.request("login")
    link = status["link"]
    if not (isinstance(link, str) and link.isascii() and link.isprintable() and
            (link.startswith("https://login.tailscale.com/") or
             link == "https://console.tailscale.com/admin/machines")):
        raise Error("service")
    state = status["state"]
    print(labels[state])
    if state in ("permission", "approval", "signature"):
        print(labels[state + "Help"])
    print(link)


def wait(client, status, field, pending, labels, timeout=None):
    """Observe progress without replaying an action or stopping its helper."""
    start = time.monotonic()
    previous = None
    while status[field] in pending:
        if timeout and time.monotonic() - start >= timeout:
            raise Error("busy")
        key = {"starting": "dotStarting", "waiting": "dotWaiting",
               "plugin": "dotWaiting"}.get(status[field], status[field])
        message = labels[key]
        if key == "preparing":
            message += f" {status['percent']}%"
        if message != previous:
            print(message, flush=True)
            previous = message
        time.sleep(0.5)
        status = client.request("status")
    return status


def usb(client, labels):
    terminal()
    status = client.request("usb", action="detect")
    while status["usb"] in ("unplugged", "multiple", "usbPermission"):
        print(labels[status["usb"]])
        if not confirm(labels["again"]):
            raise Error("cancel")
        if status["usb"] == "usbPermission":
            client.request("usb", action="cancel")
        status = client.request("usb", action="detect")
    # Retry a failed inspection even when the port has not changed.
    # Never use a write offer left by another view or a previous invocation.
    print(labels["usbRetry" if status["usb"] == "usbRetry" else "detected"])
    if not confirm(labels["inspectUSB"]):
        raise Error("cancel")
    status = wait(client, client.request("usb", action="inspect"), "usb", USB_BUSY, labels)
    action = status["usb"]
    print(labels[action])
    decision = {"install": "confirmInstall", "blank": "installUSB",
                "update": "updateUSB", "recover": "restoreUSB"}
    if action in decision:
        accepted = False
        try:
            accepted = confirm(labels[decision[action]])
        finally:
            if not accepted:
                client.request("usb", action="cancel")
        if not accepted:
            raise Error("cancel")
        status = wait(client, client.request("usb", action=action), "usb", USB_BUSY, labels)
        print(labels[status["usb"]])
    return status


def save(client, status, labels):
    terminal()
    if not status["paired"]:
        raise Error("pairing")
    replacing = status["saved"]
    if replacing and not confirm(labels["replaceSaved"]):
        raise Error("cancel")
    if status["server"]:
        print("Saving the encrypted key requires administrator approval and restarts the service.")
    print(labels["idIntro"], "https://platform.openai.com/settings/organization/tunnels",
          labels["dotIDGuide"], sep="\n")
    # Fail closed if getpass cannot turn off echo.
    with warnings.catch_warnings():
        warnings.simplefilter("error", getpass.GetPassWarning)
        tunnel = getpass.getpass(labels["dotID"] + " ", stream=sys.stdout).strip()
        if not valid_id(tunnel):
            raise Error("dotBadID")
        print(labels["serverIntro" if status["server"] else "keyIntro"],
              "https://platform.openai.com/settings/organization/api-keys",
              labels["dotKeyGuide"], labels["dotKeyHelp"], sep="\n")
        key = getpass.getpass(labels["dotKey"] + " ", stream=sys.stdout).strip()
        pair = validate({"tunnelID": tunnel, "apiKey": key})
    if not status["server"]:
        return client.request("dot-save", pair=pair, replacing=replacing)
    try:
        client.server("save", pair=pair, replacing=replacing)
    except Error as exc:
        # An interrupted first enrollment can leave a credential that is
        # only discoverable after sudo. Ask before replacing that file too.
        if replacing or str(exc) != "confirm":
            raise
        if not confirm(labels["replaceSaved"]):
            raise Error("cancel")
        client.server("save", pair=pair, replacing=True)
    status = wait(client, client.request("status"), "state", ("checking", "preparing"), labels, 300)
    if status["state"] != "ready" or status["stopped"]:
        print(labels["dotSaved"])
        return status
    return client.request("dot-connect")


def setup(client, status, labels):
    terminal()
    print("1/3", labels["macStep"])
    if status["stopped"] and not confirm(labels["resume"]):
        raise Error("cancel")
    if status["state"] == "idle" and not status["stopped"]:
        print(labels["startHelp"], "https://login.tailscale.com/start", sep="\n")
        if not confirm(labels["loginService"]):
            raise Error("cancel")
    if status["stopped"] or status["state"] not in (*LOGIN, "checking", "preparing", "ready"):
        status = client.request("connect")
    while True:
        status = wait(client, status, "state", ("checking", "preparing"), labels, 600)
        if status["state"] not in LOGIN:
            break
        login(client, labels)
        input(labels["refresh"] + " [Enter] ")
        status = client.request("refresh")
    if status["state"] != "ready":
        print(labels[status["state"]])
        return 1

    print("2/3", labels["watchStep"])
    if not status["paired"]:
        status = usb(client, labels)
        if status["usb"] not in ("current", "installed") or not status["paired"]:
            return 1
    if not status["autoDot"]:
        print(labels["watchWiFiGuide"])
        input(labels["dotNext"] + " [Enter] ")

    print("3/3", labels["dotSettings"])
    if not status["saved"] or status["dot"] == "keyRejected":
        status = save(client, status, labels)
    elif status["dot"] in ("idle", "failed"):
        try:
            # Retry the saved key after an unlock before suggesting replacement.
            status = client.request("dot-connect")
        except Error as exc:
            if str(exc) != "storage":
                raise
            status = save(client, status, labels)
    status = wait(client, status, "dot", ("starting",), labels, 75)
    if status["dot"] in ("plugin", "enableVoice"):
        if status["dot"] == "plugin" and not status["autoDot"]:
            print(labels["pluginIntro"], "https://chatgpt.com/plugins", labels["dotPlugin"],
                  "To view your saved ID, run dot-charm dot id in a private terminal.", sep="\n")
        print(labels["dotRequest"], labels["dotPrompt"], sep="\n")
        input("Press Enter after sending the request. ")
        if status["dot"] == "enableVoice":
            status = client.request("dot-connect")
    status = wait(client, status, "dot", ("starting", "plugin", "waiting"), labels, 300)
    if status["dot"] == "confirmed" and status["state"] == "ready":
        print(labels["welcome"], labels["howToTalk"], sep="\n")
        return 0
    message = status["dot"] if status["dot"] in ("enableVoice", "keyRejected") else "dotFailed"
    print(labels[message])
    return 1

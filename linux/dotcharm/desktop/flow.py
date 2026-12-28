"""Map a snapshot to a page without starting helpers or storing credentials."""
USB_BUSY = {"inspecting", "writing", "restoring"}
UPDATES = {"watchConnecting", "watchUpdating", "watchRestarting"}


def busy(status):
    return status["usb"] in USB_BUSY or status["watchUpdate"] in UPDATES


def main_page(s):
    if s["stopped"]:
        return "stopped"
    if s["state"] == "ready":
        if s["autoDot"]:
            return "home" if s["dot"] in {"starting", "waiting", "confirmed"} else "dot"
        if s["dot"] not in {"idle", "failed"}:
            return "dot"
        return "interrupted" if s["paired"] else "watch"
    if s["autoDot"] and s["state"] in {"checking", "offline"}:
        return "home"
    return "network"


def transition(page, old, new, editing, maintenance):
    if not old:
        return main_page(new)
    if new["stopped"] != old["stopped"]:
        return main_page(new)
    if page in ("settings", "uninstall", "pet") or (page == "watch" and maintenance):
        return page
    if page == "dot":
        if editing:
            return page
        if new["state"] == "ready" and new["dot"] == "confirmed":
            return "home" if old["autoDot"] or new.get("error") or not new["autoDot"] else "welcome"
    if page == "watch" and (busy(new) or new["usb"] != "unplugged"):
        return page
    if page in ("home", "stopped", "welcome", "interrupted") and old["dot"] != new["dot"]:
        return main_page(new)
    if page in ("home", "stopped") or old["state"] != new["state"]:
        return main_page(new)
    return page

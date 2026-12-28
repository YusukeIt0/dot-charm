"""One service-owned USB selection. Call these methods serially."""
import json
import re
import subprocess
import time


_TOKEN = re.compile(r"[0-9a-f]{64}")
_PORT = re.compile(r"/dev/ttyACM[0-9]+")
_LANGUAGES = ("ja", "en", "ko", "zh-Hant", "zh-Hans", "fr", "de", "it", "es")
_WRITES = ("install", "blank", "update")
_LIMIT = 2048


def _exchange(layout, **request):
    """Leave reset, write deadlines and recovery to charm-watch."""
    try:
        with subprocess.Popen([layout.helper("watch")], env=layout.helper_env(),
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, start_new_session=True) as helper:
            with helper.stdin:
                helper.stdin.write(json.dumps(request).encode())
            reply = helper.stdout.read(_LIMIT + 1)
            if len(reply) > _LIMIT:
                # Drain rather than breaking a pipe during an operation.
                while helper.stdout.read(65536):
                    pass
                return {}
        if helper.returncode == 0:
            data = json.loads(reply.decode())
            if isinstance(data, dict) and all(isinstance(v, str) for v in data.values()):
                return data
    except (OSError, ValueError, RecursionError):
        pass
    return {}


class Watch:
    def __init__(self, layout):
        self._layout = layout
        self._target = None
        self._selection = ""
        self._state = "unplugged"

    def _remember(self, state, selection=""):
        self._state = state
        self._selection = selection
        return state

    def cancel(self):
        """Discard the last check when leaving the USB flow."""
        return self._remember("detected" if self._target else self._state)

    def detect(self):
        reply = _exchange(self._layout, Action="detect")
        state = reply.get("State")
        port, instance = reply.get("Port", ""), reply.get("Selection", "")
        if state == "detected" and _PORT.fullmatch(port) and _TOKEN.fullmatch(instance):
            target = (port, instance)
            if target == self._target:
                return self._state
            self._target = target
            return self._remember("detected")
        self._target = None
        if state in ("unplugged", "multiple", "usbPermission"):
            return self._remember(state)
        return self._remember("usbRetry")

    def _after_reset(self):
        # esptool returns before the kernel finishes re-enumerating the
        # device. Stop as soon as a candidate or ambiguous result appears.
        for _ in range(8):
            time.sleep(0.25)
            state = self.detect()
            # sysfs and udev permissions may lag behind node creation.
            if state in ("detected", "multiple"):
                break
        return state

    def perform(self, action, language, ready):
        if action == "cancel":
            return self.cancel()
        previous = self._target
        state = self.detect()
        before = self._target
        if before is None or (previous is not None and previous != before):
            return state
        selection = self._selection
        self.cancel()  # Every attempt consumes the previous authorization.
        if language not in _LANGUAGES:
            return self._remember("usbRetry")
        if action != "inspect":
            if action != state or not selection:
                return self._remember("usbRetry")
            if action != "recover" and ready is not True:
                return self._remember("needsNetwork")
        reply = _exchange(self._layout, Action=action, Port=before[0], Language=language,
                          Selection="" if action == "inspect" else selection)

        result = reply.get("State")
        checked = action == "inspect" and result in (*_WRITES, "recover", "current")
        # Only a completed installation has already waited for the boot message.
        detected = self.detect() if result == "installed" else self._after_reset()
        if not self._target or self._target[0] != before[0]:
            return detected
        if result in ("unsupported", "usbPermission", "needsNetwork"):
            return self._remember(result)
        if checked:
            if result != "recover" and ready is not True:
                return self._remember("needsNetwork")
            # Bind the hardware token to this instance on the same port.
            # Go checks the board identity again before writing.
            token = reply.get("Selection", "")
            if _TOKEN.fullmatch(token):
                return self._remember(result, "" if result == "current" else token)
        elif result == "recover" and before == self._target and reply.get("Selection") == selection:
            return self._remember("recover", selection)
        elif action == "recover" and result == "restored":
            return self._remember(result)
        elif action in _WRITES and result in ("installed", "current"):
            return self._remember(result)
        return self._remember("usbRetry")

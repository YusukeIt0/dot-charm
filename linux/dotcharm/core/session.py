"""Session state. The service owns persistence, processes and serialization."""
from dataclasses import dataclass, replace
import re

from ..protocol import Error, LANGUAGES

BUSY = {"inspecting", "writing", "restoring"}
UPDATING = {"watchConnecting", "watchUpdating", "watchRestarting"}
ACTIVE = {"starting", "plugin", "waiting", "enableVoice", "confirmed"}


@dataclass(frozen=True)
class Preferences:
    language: str
    version: int = 1
    network: bool = False
    stopped: bool = False
    paired: bool = False
    slot: str = ""
    resume: bool = False

    def __post_init__(self):
        if (type(self.version) is not int or self.version != 1 or self.language not in LANGUAGES
                or any(type(v) is not bool for v in (self.network, self.stopped, self.paired, self.resume))
                or not isinstance(self.slot, str) or not re.fullmatch(r"(?:[0-9a-f]{32})?", self.slot)
                or (self.stopped and self.network) or (self.resume and not (self.paired and self.slot))):
            raise Error("settings")

    def new_key(self, slot):
        # A new credential must earn its own voice-enabled reply.
        return replace(self, slot=slot, resume=False)


@dataclass
class Relay:
    state: str = "idle"
    watch: str = "unknown"
    watchUpdate: str = ""
    offer: int = 0
    pet: str = ""
    percent: int = 0
    link: str = ""

    def __post_init__(self):
        if self.state != "ready":
            self.watch, self.pet, self.watchUpdate = "unknown", "", ""
        if self.watchUpdate not in ("", "watchFailed", "watchOffline"):
            self.offer = 0
        if self.watch != "recent":
            self.offer = 0
            if self.watchUpdate not in UPDATING | {"watchUnconfirmed", "watchOffline"}:
                self.watchUpdate = ""

    def may_install(self, offer):
        return (self.state == "ready" and self.watch == "recent"
                and type(offer) is int and 0 < offer == self.offer)

    def may_retry(self, prefs):
        return prefs.network and not prefs.stopped and self.state == "offline"


@dataclass
class Conversation:
    dot: str = "idle"
    sync: str = "confirm"
    awaiting: bool = False

    def request_pet(self):
        if self.dot != "confirmed" or self.sync == "checking":
            raise Error("confirm")
        self.sync, self.awaiting = "checking", True

    def receive(self, signal):
        if signal == "fetchPet":
            self.awaiting = False
            return
        results = {"petWaiting": "waiting", "petDone": "done",
                   "petSame": "same", "petFailed": "failed"}
        if signal in results:
            if not self.awaiting and self.dot == "confirmed" and self.sync in ("checking", "waiting"):
                self.sync = results[signal]
            return
        self.sync, self.awaiting = "confirm", False
        if signal == "keyRejected" and self.dot in ACTIVE:
            self.dot = "keyRejected"
        elif signal == "setup" and self.dot in {"starting", "waiting", "confirmed", "enableVoice"}:
            self.dot = "plugin"
        elif signal == "waiting" and self.dot in {"starting", "plugin"}:
            self.dot = "waiting"
        elif signal in {"confirmed", "enableVoice"} and self.dot == "waiting":
            self.dot = signal
        else:
            self.dot = "failed"

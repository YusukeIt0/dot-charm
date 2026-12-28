"""Resolve only the selected credential. Never fall back to a different store."""
import asyncio

from ..host import secrets
from ..protocol import Error, validate


class Keys:
    def __init__(self, layout, settings):
        self.settings = settings
        self.server = (layout.bundle / "server").is_file()
        self.desktop = None if self.server else secrets.Desktop(layout)
        self._credential = None
        self.unavailable = False

    def enroll(self, prefs):
        if self.server:
            try:
                self._credential = secrets.server_credential()
            except Error:
                self.unavailable = True
            if self._credential:
                slot, pair = self._credential
                validate(pair)
                if slot != prefs.slot:
                    return prefs.new_key(slot)
            elif prefs.slot:
                # A retained home directory may outlive the system credential.
                # Keep the service and explicit re-enrollment available.
                self.unavailable = True
        return prefs

    async def load(self, slot):
        if not slot:
            raise Error("credentials")
        if self.server:
            if not self._credential or self._credential[0] != slot:
                raise Error("storage")
            return validate(self._credential[1])
        return validate(await asyncio.to_thread(self.desktop.load, slot))

    async def save(self, prefs, pair, replacing, commit):
        if self.server:
            raise Error("unsupported")
        validate(pair)
        if type(replacing) is not bool or bool(prefs.slot) != replacing:
            raise Error("confirm")
        # An explicitly confirmed replacement can repair a missing keyring
        # item. The new entry must be independently stored and read back first.
        slot = await asyncio.to_thread(self.desktop.save, pair)
        # The active slot and resume consent must change in one transaction.
        try:
            commit(prefs.new_key(slot))
        except Error:
            # Never delete a credential if a rename might already be visible.
            if self.settings.read(prefs.language).slot != slot:
                await asyncio.to_thread(self.desktop.remove, slot)
            raise
        if prefs.slot:
            try:
                await asyncio.to_thread(self.desktop.remove, prefs.slot)
            except Error:
                pass  # The old slot is no longer referenced.

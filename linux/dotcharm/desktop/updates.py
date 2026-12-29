"""Schedule one release lookup at a time, independently of the service worker."""
from threading import Thread

from ..protocol import Error

FIRST_RETRY = 5 * 60
MAX_RETRY = 6 * 60 * 60
DAILY = 24 * 60 * 60


class UpdateChecks:
    def __init__(self, loop, lookup, notify):
        self.loop, self.lookup, self.notify = loop, lookup, notify
        self.timer = None
        self.retry = FIRST_RETRY
        self.running = self.closed = False

    def check(self):
        if self.timer:
            self.loop.source_remove(self.timer)
        self._start()

    def _start(self):
        self.timer = None
        if not self.closed and not self.running:
            self.running = True
            # An offline request must not delay status checks or shutdown.
            Thread(target=self._fetch, daemon=True).start()
        return False

    def _fetch(self):
        try:
            offer = self.lookup()
        except Error:
            self.loop.idle_add(self._finish, None, True)
        else:
            self.loop.idle_add(self._finish, offer, False)

    def _finish(self, offer, failed):
        if self.closed:
            return False
        self.running = False
        delay = self.retry if failed else DAILY
        self.retry = min(MAX_RETRY, delay * 3) if failed else FIRST_RETRY
        self.timer = self.loop.timeout_add_seconds(delay, self._start)
        self.notify(offer, failed)
        return False

    def close(self):
        self.closed = True
        if self.timer:
            self.loop.source_remove(self.timer)
            self.timer = None

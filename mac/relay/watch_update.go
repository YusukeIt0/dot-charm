package main

import (
	"net/http"
	"strconv"
	"sync"
	"time"
)

// The authenticated watch supplies a signed offer's build number. A click
// only authorizes this version, once, on the current paired service.
type watchUpdate struct {
	mu             sync.Mutex
	offer, pending uint32
	seen, started  time.Time
	shown          time.Time
	sent           bool
	result         string
}

// A healthy idle watch checks in every five minutes.
const watchFresh = 6 * time.Minute

func (u *watchUpdate) expired(now time.Time) bool {
	if u.sent {
		return now.Sub(u.started) >= 3*time.Minute
	}
	return now.Sub(u.started) >= watchFresh
}

func number(s string) uint32 {
	n, err := strconv.ParseUint(s, 10, 32)
	if err != nil {
		return 0
	}
	return uint32(n)
}

func (u *watchUpdate) report(w http.ResponseWriter, r *http.Request, now time.Time) {
	u.mu.Lock()
	defer u.mu.Unlock()
	build := number(r.Header.Get("X-Charm-Build"))
	next := number(r.Header.Get("X-Charm-Offer"))
	if build == 0 || next <= build {
		next = 0
	}
	u.seen, u.offer = now, next
	if u.pending == 0 {
		u.result = ""
		return
	}
	switch {
	case build == u.pending && u.sent:
		u.result = "watchUpdated"
	case u.sent && !u.expired(now):
		return
	case next == u.pending && !u.sent && !u.expired(now):
		w.Header().Set("X-Charm-Install", strconv.FormatUint(uint64(next), 10))
		u.sent, u.started = true, now
		return
	default:
		u.result = "watchUnconfirmed"
	}
	u.pending = 0
	u.shown = time.Time{}
}

func (u *watchUpdate) display(e event, request uint32, now time.Time) event {
	u.mu.Lock()
	defer u.mu.Unlock()
	if u.pending == 0 && !u.shown.IsZero() && now.Sub(u.shown) >= 30*time.Second {
		u.result = ""
	}
	if now.Sub(u.seen) >= watchFresh {
		u.offer = 0
	}
	if u.pending != 0 && u.expired(now) {
		u.pending = 0
		u.shown = time.Time{}
		u.result = "watchUnconfirmed"
	}
	if request != 0 && u.pending == 0 {
		u.shown = time.Time{}
		if request == u.offer {
			u.pending, u.started, u.sent, u.result = request, now, false, "watchUpdating"
		} else {
			u.result = "watchUnconfirmed"
		}
	}
	if u.pending == 0 {
		e.Offer = u.offer
		if u.result != "" && u.shown.IsZero() {
			u.shown = now
		}
	}
	e.WatchUpdate = u.result
	return e
}

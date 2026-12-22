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
	ticket         uint64
	deadline       time.Time
	sent           bool
	result         string
}

// A healthy idle watch checks in every five minutes.
const watchFresh = 6 * time.Minute

func (u *watchUpdate) expired(now time.Time) bool {
	// Until the watch rotates its ticket, we cannot tell receipt from a
	// dropped response. Keep the original delivery deadline independent
	// of the three minutes allowed to confirm the last attempt.
	if (!u.sent || u.ticket != 0) && now.Before(u.deadline) {
		return false
	}
	return !u.sent || now.Sub(u.started) >= 3*time.Minute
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
	// A watch keeps this volatile ticket until it receives the command.
	// A changed or absent ticket can never revive an old approval.
	ticket, err := strconv.ParseUint(r.Header.Get("X-Charm-Ticket"), 10, 64)
	if err != nil {
		ticket = 0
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
		if next != u.pending || u.ticket != ticket {
			u.ticket = 0
		}
		if u.ticket != 0 && now.Before(u.deadline) {
			u.install(w, now)
		}
		return
	case next == u.pending && !u.sent && !u.expired(now):
		// Bind on first delivery, never to a previous command's spent ticket.
		u.ticket = ticket
		u.install(w, now)
		return
	default:
		u.result = "watchUnconfirmed"
	}
	u.pending = 0
	u.shown = time.Time{}
}

func (u *watchUpdate) install(w http.ResponseWriter, now time.Time) {
	w.Header().Set("X-Charm-Install", strconv.FormatUint(uint64(u.pending), 10))
	u.sent, u.started = true, now
	if u.ticket != 0 {
		w.Header().Set("X-Charm-Remaining-Ms", strconv.FormatInt(u.deadline.Sub(now).Milliseconds(), 10))
	}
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
			u.ticket, u.deadline = 0, now.Add(watchFresh)
			u.pending, u.sent, u.result = request, false, "watchUpdating"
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

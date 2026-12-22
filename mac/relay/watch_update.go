package main

import (
	"net/http"
	"strconv"
	"sync"
	"time"
)

// Only an authenticated offer can authorize one build on one paired watch.
// A wake-up carries no authority. Delivery uses a new, short-lived request.
type watchUpdate struct {
	mu                             sync.Mutex
	offer, pending                 uint32
	seen, started, shown, deadline time.Time
	ticket, offeredTicket, spent   uint64
	sent, received, fast, woke     bool
	result, state                  string
	wake                           chan struct{}
}

const (
	watchFresh     = 6 * time.Minute
	deliveryWindow = 20 * time.Second
)

func (u *watchUpdate) expired(now time.Time) bool {
	if !u.received && now.Before(u.deadline) {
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

func ticketOf(r *http.Request) uint64 {
	t, err := strconv.ParseUint(r.Header.Get("X-Charm-Ticket"), 10, 64)
	if err != nil {
		return 0
	}
	return t
}

func (u *watchUpdate) finish(result string) {
	u.pending = 0
	u.shown = time.Time{}
	u.result = result
}

func (u *watchUpdate) timeout() {
	if u.sent || u.woke {
		u.finish("watchUnconfirmed")
	} else {
		u.finish("watchOffline")
	}
}

// Wait only while the watch has an update. Never hold the mutex during a
// network wait, and handle a click either side of registering this listener.
func (u *watchUpdate) listen(w http.ResponseWriter, r *http.Request) {
	version := number(r.Header.Get("X-Charm-Offer"))
	if version == 0 {
		w.WriteHeader(http.StatusBadRequest)
		return
	}
	u.mu.Lock()
	if u.wake == nil {
		u.wake = make(chan struct{})
	}
	wake := u.wake
	u.mu.Unlock()
	if !u.waiting(version, time.Now()) {
		select {
		case <-r.Context().Done():
			return
		case <-time.After(50 * time.Second):
		case <-wake:
		}
	}
	// A matched wait proves contact, not delivery. A recording or a pending
	// reply may still keep the watch from asking for the command in time.
	u.mu.Lock()
	matched := u.pending == version && !u.received && time.Now().Before(u.deadline) && r.Context().Err() == nil
	if matched {
		u.woke = true
	}
	u.mu.Unlock()
	if matched {
		w.WriteHeader(http.StatusOK)
	} else {
		w.WriteHeader(http.StatusNoContent)
	}
}

func (u *watchUpdate) waiting(version uint32, now time.Time) bool {
	u.mu.Lock()
	defer u.mu.Unlock()
	return u.pending == version && !u.received && now.Before(u.deadline)
}

// These acknowledgements never grant an install. The first check-in with
// the requested running build is the only success signal.
func (u *watchUpdate) progress(r *http.Request, now time.Time) {
	u.mu.Lock()
	defer u.mu.Unlock()
	if u.pending == 0 || !u.sent || u.expired(now) || u.ticket == 0 || u.ticket != ticketOf(r) ||
		u.pending != number(r.Header.Get("X-Charm-Offer")) {
		return
	}
	switch r.Header.Get("X-Charm-Stage") {
	case "installing":
		if u.result != "watchRestarting" {
			u.result = "watchUpdating"
		}
	case "restart":
		u.result = "watchRestarting"
	case "failed":
		u.finish("watchFailed")
	case "charge":
		u.state = "charge"
		u.finish("watchCharge")
	case "busy":
		u.state = "busy"
		u.finish("watchBusy")
	default:
		return
	}
	u.received = true
	// Acknowledgement retires the ticket immediately. A retry needs a
	// fresh offer from the watch, even if a click races the next report.
	u.spent = u.ticket
	u.offer, u.offeredTicket = 0, 0
}

func (u *watchUpdate) report(w http.ResponseWriter, r *http.Request, now time.Time) {
	u.mu.Lock()
	defer u.mu.Unlock()
	build := number(r.Header.Get("X-Charm-Build"))
	next := number(r.Header.Get("X-Charm-Offer"))
	if build == 0 || next <= build {
		next = 0
	}
	ticket := ticketOf(r)
	state := r.Header.Get("X-Charm-State")
	if ticket != 0 && ticket == u.spent && next != 0 {
		return
	}
	u.seen, u.offer, u.offeredTicket, u.state = now, next, ticket, state
	if u.pending == 0 {
		// A second contact (for example, confirming a Pet transfer) can
		// arrive before the next dashboard refresh. Keep the outcome visible.
		switch u.result {
		case "watchUpdated":
			if next != 0 {
				u.result = ""
			}
		case "watchOffline", "watchFailed":
			if next == 0 && state != "recovered" {
				u.result = ""
			}
		default:
			u.result = ""
		}
		return
	}
	switch {
	case build == u.pending && u.sent:
		u.finish("watchUpdated")
	case u.sent && u.fast && !u.received && ticket != 0 && ticket == u.ticket &&
		next == u.pending && !now.Before(u.deadline):
		// The ticket survives only when the install response was lost.
		// Never replay it after expiry, even if this is a retry of a failed install.
		switch state {
		case "charge":
			u.finish("watchCharge")
		case "busy":
			u.finish("watchBusy")
		default:
			u.finish("watchFailed")
		}
	case u.expired(now):
		u.timeout()
	case u.sent:
		if next != u.pending || u.ticket != ticket {
			u.received = true
			switch state {
			case "ready":
				// A capable watch stops checking in during an install. The
				// same offer with a fresh ticket means the command was dropped.
				if u.fast && next == u.pending && ticket != 0 && ticket != u.ticket {
					u.finish("watchFailed")
				}
			case "recovered", "failed":
				u.finish("watchFailed")
			case "busy":
				u.finish("watchBusy")
			case "charge":
				u.finish("watchCharge")
			}
		} else if !u.received && ticket != 0 && now.Before(u.deadline) {
			switch state {
			case "busy":
				u.finish("watchBusy")
			case "charge":
				u.finish("watchCharge")
			default:
				u.install(w, now)
			}
		}
	case next != u.pending || (u.fast && (ticket == 0 || ticket != u.ticket)):
		u.finish("watchUnconfirmed")
	case state == "busy":
		u.finish("watchBusy")
	case state == "charge":
		u.finish("watchCharge")
	case u.fast && state != "ready" && state != "failed":
		u.finish("watchUnconfirmed")
	default:
		u.ticket = ticket
		u.install(w, now)
	}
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
		u.offer, u.state = 0, ""
	}
	if u.pending != 0 && u.expired(now) {
		u.timeout()
	}
	if request != 0 && u.pending == 0 {
		if u.offer == 0 && u.result == "watchFailed" {
			e.WatchUpdate = u.result
			return e
		}
		if request == u.offer {
			u.shown = time.Time{}
			u.ticket, u.deadline = 0, now.Add(watchFresh)
			u.fast = u.state != ""
			if u.fast {
				u.ticket, u.deadline = u.offeredTicket, now.Add(deliveryWindow)
			}
			u.pending, u.sent, u.received, u.result = request, false, false, "watchConnecting"
			u.woke = false
			if u.wake != nil {
				close(u.wake)
				u.wake = nil
			}
		} else {
			u.finish("watchUnconfirmed")
		}
	}
	if u.pending == 0 {
		e.Offer = u.offer
		if u.result != "" && u.shown.IsZero() {
			u.shown = now
		}
	}
	e.WatchUpdate = u.result
	if u.pending != 0 && u.sent && u.result == "watchConnecting" && !now.Before(u.deadline) && u.fast {
		// The response might have reached the watch. Keep listening for its
		// boot report, but never send another instruction after the deadline.
		e.WatchUpdate = "watchUnconfirmed"
	}
	if u.pending == 0 && u.result == "" {
		switch u.state {
		case "current":
			e.WatchUpdate = "watchCurrent"
		case "busy":
			e.WatchUpdate = "watchBusy"
		case "charge":
			e.WatchUpdate = "watchCharge"
		}
	}
	return e
}

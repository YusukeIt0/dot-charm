package main

import (
	"crypto/tls"
	"crypto/x509"
	"net/http/httptest"
	"testing"
	"time"
)

func TestWatchUpdateConsent(t *testing.T) {
	s := &petService{}
	now := time.Now()
	report := func(build, offer string, authenticated bool) string {
		r := httptest.NewRequest("GET", "/v1/pet", nil)
		if authenticated {
			r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{}}}
		}
		r.Header.Set("X-Charm-Build", build)
		r.Header.Set("X-Charm-Offer", offer)
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		return w.Header().Get("X-Charm-Install")
	}
	display := func(request uint32, at time.Time) event { return s.updates.display(event{}, request, at) }
	if report("1", "2", false) != "" || display(0, now).Offer != 0 {
		t.Fatal("unpaired")
	}
	if report("1", "2", true) != "" || display(0, now).Offer != 2 {
		t.Fatal("missing offer")
	}
	if display(3, now).WatchUpdate != "watchUnconfirmed" || report("1", "2", true) != "" {
		t.Fatal("wrong version")
	}
	if display(0, now).WatchUpdate != "" {
		t.Fatal("stale unconfirmed result")
	}
	if display(2, now).WatchUpdate != "watchUpdating" || report("1", "2", true) != "2" || report("1", "2", true) != "" {
		t.Fatal("not exactly once")
	}
	if display(0, now).WatchUpdate != "watchUpdating" {
		t.Fatal("reported success without boot")
	}
	report("2", "0", true)
	if display(0, now).WatchUpdate != "watchUpdated" {
		t.Fatal("missing acknowledgement")
	}
	if display(0, now.Add(31*time.Second)).WatchUpdate != "" {
		t.Fatal("result did not expire")
	}
	report("2", "3", true)
	if display(0, now).WatchUpdate != "" {
		t.Fatal("stale success")
	}
	if display(3, now.Add(7*time.Minute)).WatchUpdate != "watchUnconfirmed" {
		t.Fatal("stale offer")
	}
	report("2", "3", true)
	display(3, now)
	if report("2", "4", true) != "" || display(0, now).WatchUpdate != "watchUnconfirmed" {
		t.Fatal("changed version")
	}
	display(4, now)
	if display(0, now.Add(5*time.Minute)).WatchUpdate != "watchUpdating" {
		t.Fatal("expired before next check")
	}
	if display(0, now.Add(7*time.Minute)).WatchUpdate != "watchUnconfirmed" || report("2", "4", true) != "" {
		t.Fatal("late install")
	}
}

func TestLostInstallResponse(t *testing.T) {
	for _, tc := range []struct {
		name, next string
		delay      time.Duration
		retry      bool
	}{
		{"dropped", "101", 5 * time.Second, true},
		{"received", "102", 5 * time.Second, false},
		{"reboot", "203", 5 * time.Second, false},
		{"missing", "", 5 * time.Second, false},
		{"late", "101", watchFresh, false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			var u watchUpdate
			start := time.Now()
			report := func(ticket string, elapsed time.Duration) string {
				r := httptest.NewRequest("GET", "/v1/pet", nil)
				r.Header.Set("X-Charm-Build", "1")
				r.Header.Set("X-Charm-Offer", "2")
				r.Header.Set("X-Charm-Ticket", ticket)
				w := httptest.NewRecorder()
				u.report(w, r, start.Add(elapsed))
				if w.Header().Get("X-Charm-Install") != "" && number(w.Header().Get("X-Charm-Remaining-Ms")) != uint32((watchFresh-elapsed).Milliseconds()) {
					t.Fatal("extended approval")
				}
				return w.Header().Get("X-Charm-Install")
			}
			// First contact may only come near the end of the six-minute window.
			first := time.Second
			if tc.delay == watchFresh {
				first = watchFresh - time.Second
			}
			if report("101", 0) != "" || u.display(event{}, 2, start).WatchUpdate != "watchUpdating" || report("101", first) != "2" {
				t.Fatal("approval")
			}
			if (report(tc.next, tc.delay) == "2") != tc.retry {
				t.Fatal("incorrect recovery")
			}
			if report("102", tc.delay+time.Second) != "" || report("101", tc.delay+2*time.Second) != "" {
				t.Fatal("replayed after receipt")
			}
		})
	}
}

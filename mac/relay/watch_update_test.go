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

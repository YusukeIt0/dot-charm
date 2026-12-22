package main

import (
	"crypto/tls"
	"crypto/x509"
	"net/http"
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
	if display(2, now).WatchUpdate != "watchConnecting" || report("1", "2", true) != "2" || report("1", "2", true) != "" {
		t.Fatal("not exactly once")
	}
	if display(0, now).WatchUpdate != "watchConnecting" {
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
	if display(0, now.Add(5*time.Minute)).WatchUpdate != "watchConnecting" {
		t.Fatal("expired before next check")
	}
	if display(0, now.Add(7*time.Minute)).WatchUpdate != "watchOffline" || report("2", "4", true) != "" {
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
			if report("101", 0) != "" || u.display(event{}, 2, start).WatchUpdate != "watchConnecting" || report("101", first) != "2" {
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

func TestUpdateRecoveryWindows(t *testing.T) {
	var u watchUpdate
	start := time.Now()
	at := func(sec int) time.Time { return start.Add(time.Duration(sec) * time.Second) }
	report := func(sec int, build, ticket string, want int) {
		t.Helper()
		req := httptest.NewRequest("GET", "/v1/pet", nil)
		req.Header.Set("X-Charm-Build", build)
		req.Header.Set("X-Charm-Offer", "2")
		req.Header.Set("X-Charm-Ticket", ticket)
		w := httptest.NewRecorder()
		u.report(w, req, at(sec))
		if got := w.Header().Get("X-Charm-Install"); (got == "2") != (want > 0) || int(number(w.Header().Get("X-Charm-Remaining-Ms"))) != want*1000 {
			t.Fatalf("incorrect delivery at %ds", sec)
		}
	}
	approve := func(sec int) {
		t.Helper()
		if u.display(event{}, 2, at(sec)).WatchUpdate != "watchConnecting" {
			t.Fatal("approval failed")
		}
	}
	report(0, "1", "101", 0)
	approve(0)
	report(1, "1", "101", 359)
	report(170, "1", "101", 190)
	if u.display(event{}, 0, at(190)).WatchUpdate != "watchConnecting" {
		t.Fatal("lost retry window")
	}
	report(240, "1", "101", 120)
	report(362, "1", "101", 0)
	if u.display(event{}, 0, at(390)).WatchUpdate != "watchConnecting" {
		t.Fatal("lost confirmation window")
	}
	report(400, "2", "102", 0)
	if u.display(event{}, 0, at(401)).WatchUpdate != "watchUpdated" {
		t.Fatal("missing confirmation")
	}

	// No contact for more than three minutes. Retain the approval until
	// its deadline, without relying on any earlier retries.
	report(500, "1", "103", 0)
	approve(500)
	report(501, "1", "103", 359)
	if u.display(event{}, 0, at(700)).WatchUpdate != "watchConnecting" {
		t.Fatal("gave up before approval expiry")
	}
	report(740, "1", "103", 120)
	// Receipt rotates the ticket. After the confirmation window, a fresh
	// click can reach the watch even if its next check has a new ticket.
	report(741, "1", "104", 0)
	if got := u.display(event{}, 0, at(921)); got.WatchUpdate != "watchUnconfirmed" || got.Offer != 2 {
		t.Fatal("cannot approve again")
	}
	approve(922)
	report(1040, "1", "105", 242)
	report(1041, "1", "106", 0)
	report(1042, "1", "105", 0)
}

// Live pairing is covered in TestPairedPetTransfer. Drive the same handler
// with a synthetic verified peer here so timeouts can use a controlled clock.
func TestWatchWakeAndProgress(t *testing.T) {
	s := &petService{}
	call := func(stage, ticket, version string) *httptest.ResponseRecorder {
		r := httptest.NewRequest("GET", "/v1/watch", nil)
		r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{}}}
		r.Header.Set("X-Charm-Stage", stage)
		r.Header.Set("X-Charm-Ticket", ticket)
		r.Header.Set("X-Charm-Offer", version)
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		return w
	}
	w := httptest.NewRecorder()
	s.ServeHTTP(w, httptest.NewRequest("GET", "/v1/watch", nil))
	if w.Code != 404 || call("wait", "", "0").Code != 400 {
		t.Fatal("invalid listener")
	}
	report := func(version, ticket string) string {
		r := httptest.NewRequest("GET", "/v1/pet", nil)
		r.TLS = &tls.ConnectionState{VerifiedChains: [][]*x509.Certificate{{}}}
		r.Header.Set("X-Charm-Build", version)
		r.Header.Set("X-Charm-Offer", "4")
		r.Header.Set("X-Charm-Ticket", ticket)
		r.Header.Set("X-Charm-State", "ready")
		w := httptest.NewRecorder()
		s.ServeHTTP(w, r)
		return w.Header().Get("X-Charm-Install")
	}
	check := func(request uint32, status string) {
		t.Helper()
		if got := s.updates.display(event{}, request, time.Now()).WatchUpdate; got != status {
			t.Fatalf("%q, want %q", got, status)
		}
	}
	report("3", "123")
	result := make(chan *httptest.ResponseRecorder, 1)
	go func() { result <- call("wait", "", "4") }()
	deadline := time.Now().Add(2 * time.Second)
	for {
		s.updates.mu.Lock()
		listening := s.updates.wake != nil
		s.updates.mu.Unlock()
		if listening {
			break
		}
		if time.Now().After(deadline) {
			t.Fatal("listener did not start")
		}
		time.Sleep(time.Millisecond)
	}
	check(4, "watchConnecting")
	select {
	case w := <-result:
		if w.Code != 200 || w.Header().Get("X-Charm-Install") != "" {
			t.Fatal("wake must only prompt a check")
		}
	case <-time.After(time.Second):
		t.Fatal("missed click")
	}
	if call("wait", "", "4").Code != 200 {
		t.Fatal("missed click before listen")
	}
	if report("3", "123") != "4" {
		t.Fatal("no command")
	}
	check(0, "watchConnecting")
	call("installing", "124", "4")
	call("restart", "123", "5")
	check(0, "watchConnecting")
	call("installing", "123", "4")
	check(0, "watchUpdating")
	if report("3", "123") != "" {
		t.Fatal("receipt must invalidate delivery")
	}
	call("restart", "123", "4")
	call("installing", "123", "4")
	check(0, "watchRestarting")
	report("4", "987")
	report("4", "987") // Pet confirmation before the next dashboard refresh.
	check(0, "watchUpdated")
}

func TestWatchDeliveryDeadline(t *testing.T) {
	for _, tc := range []struct {
		state, ticket, want string
		delay               time.Duration
	}{
		{"ready", "51", "watchOffline", deliveryWindow},
		{"ready", "52", "watchUnconfirmed", time.Second},
		{"busy", "51", "watchBusy", time.Second},
		{"charge", "51", "watchCharge", time.Second},
	} {
		t.Run(tc.want, func(t *testing.T) {
			var u watchUpdate
			start := time.Now()
			report := func(state, ticket string, elapsed time.Duration) string {
				r := httptest.NewRequest("GET", "/v1/pet", nil)
				r.Header.Set("X-Charm-Build", "3")
				r.Header.Set("X-Charm-Offer", "4")
				r.Header.Set("X-Charm-State", state)
				r.Header.Set("X-Charm-Ticket", ticket)
				w := httptest.NewRecorder()
				u.report(w, r, start.Add(elapsed))
				return w.Header().Get("X-Charm-Install")
			}
			report("ready", "51", 0)
			u.display(event{}, 4, start)
			if report(tc.state, tc.ticket, tc.delay) != "" || u.display(event{}, 0, start.Add(tc.delay)).WatchUpdate != tc.want {
				t.Fatal("invalid consent")
			}
			if report("ready", "52", time.Minute) != "" {
				t.Fatal("delayed install without consent")
			}
			u.display(event{}, 4, start.Add(time.Minute))
			if report("ready", "52", time.Minute+time.Second) != "4" {
				t.Fatal("fresh click failed")
			}
			r := httptest.NewRequest("GET", "/v1/watch", nil)
			r.Header.Set("X-Charm-Offer", "4")
			r.Header.Set("X-Charm-Stage", "failed")
			r.Header.Set("X-Charm-Ticket", "52")
			u.progress(r, start.Add(time.Minute+2*time.Second))
			failed := u.display(event{}, 0, start.Add(time.Minute+3*time.Second))
			if failed.WatchUpdate != "watchFailed" || failed.Offer != 0 {
				t.Fatal("failure showed a spent ticket")
			}
			u.display(event{}, 4, start.Add(time.Minute+3*time.Second))
			if report("ready", "52", time.Minute+4*time.Second) != "" ||
				u.display(event{}, 0, start.Add(time.Minute+4*time.Second)).Offer != 0 {
				t.Fatal("premature retry")
			}
			if report("failed", "53", time.Minute+5*time.Second) != "" ||
				u.display(event{}, 0, start.Add(time.Minute+5*time.Second)).Offer != 4 {
				t.Fatal("missing fresh offer")
			}
			u.display(event{}, 4, start.Add(time.Minute+6*time.Second))
			if report("failed", "53", time.Minute+7*time.Second) != "4" {
				t.Fatal("fresh retry was rejected")
			}
		})
	}
}

func TestDiscardedWatchCommand(t *testing.T) {
	var u watchUpdate
	now := time.Now()
	report := func(ticket string) string {
		t.Helper()
		r := httptest.NewRequest("GET", "/v1/pet", nil)
		r.Header.Set("X-Charm-Build", "3")
		r.Header.Set("X-Charm-Offer", "4")
		r.Header.Set("X-Charm-State", "ready")
		r.Header.Set("X-Charm-Ticket", ticket)
		w := httptest.NewRecorder()
		u.report(w, r, now)
		return w.Header().Get("X-Charm-Install")
	}
	report("101")
	u.display(event{}, 4, now)
	if report("101") != "4" {
		t.Fatal("initial delivery")
	}
	now = now.Add(time.Second)
	if report("102") != "" {
		t.Fatal("automatic delivery to a new ticket")
	}
	if got := u.display(event{}, 0, now); got.WatchUpdate != "watchFailed" || got.Offer != 4 {
		t.Fatal("missing immediate retry")
	}
	if report("102") != "" {
		t.Fatal("retried without a new click")
	}
	if u.display(event{}, 4, now).WatchUpdate != "watchConnecting" || report("102") != "4" {
		t.Fatal("new confirmation not delivered")
	}
}

func TestWatchCommandLostPastDeadline(t *testing.T) {
	for _, state := range []string{"ready", "failed", "charge"} {
		t.Run(state, func(t *testing.T) {
			var u watchUpdate
			now := time.Now()
			report := func(state string) string {
				t.Helper()
				r := httptest.NewRequest("GET", "/v1/pet", nil)
				r.Header.Set("X-Charm-Build", "3")
				r.Header.Set("X-Charm-Offer", "4")
				r.Header.Set("X-Charm-State", state)
				r.Header.Set("X-Charm-Ticket", "200")
				w := httptest.NewRecorder()
				u.report(w, r, now)
				return w.Header().Get("X-Charm-Install")
			}
			report("ready")
			u.display(event{}, 4, now)
			if report("ready") != "4" {
				t.Fatal("delivery")
			}
			now = now.Add(deliveryWindow + time.Second)
			if report(state) != "" {
				t.Fatal("expired response replayed")
			}
			want := "watchFailed"
			if state == "charge" {
				want = "watchCharge"
			}
			if e := u.display(event{}, 0, now); e.WatchUpdate != want || e.Offer != 4 {
				t.Fatalf("status %v", e)
			}
			if state == "charge" {
				state = "ready"
			}
			if report(state) != "" {
				t.Fatal("new consent missing")
			}
			u.display(event{}, 4, now)
			if report(state) != "4" {
				t.Fatal("retry blocked")
			}
		})
	}
}

func TestWatchWakeWithoutDelivery(t *testing.T) {
	var u watchUpdate
	start := time.Now()
	offer := httptest.NewRequest("GET", "/v1/pet", nil)
	offer.Header.Set("X-Charm-Build", "3")
	offer.Header.Set("X-Charm-Offer", "4")
	offer.Header.Set("X-Charm-State", "ready")
	offer.Header.Set("X-Charm-Ticket", "81")
	u.report(httptest.NewRecorder(), offer, start)
	u.display(event{}, 4, start)
	wait := httptest.NewRequest("GET", "/v1/watch", nil)
	wait.Header.Set("X-Charm-Offer", "4")
	w := httptest.NewRecorder()
	u.listen(w, wait)
	if w.Code != http.StatusOK || w.Header().Get("X-Charm-Install") != "" {
		t.Fatal("expected wake only")
	}
	now := start.Add(deliveryWindow)
	if got := u.display(event{}, 0, now); got.WatchUpdate != "watchUnconfirmed" || got.Offer != 4 {
		t.Fatalf("contact without delivery: %+v", got)
	}
	late := httptest.NewRecorder()
	u.report(late, offer, now)
	if late.Header().Get("X-Charm-Install") != "" {
		t.Fatal("expired wake authorized an install")
	}
	// A retry must not inherit contact from the previous confirmation.
	u.display(event{}, 4, now)
	if got := u.display(event{}, 0, now.Add(deliveryWindow)); got.WatchUpdate != "watchOffline" {
		t.Fatalf("no contact: %+v", got)
	}
}

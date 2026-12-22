package main

import (
	"encoding/json"
	"io"
	"net"
	"net/http"
	"strings"
	"testing"
	"testing/synctest"
	"time"
)

// Exercise the actual local socket and timer, with a virtual clock. No
// callbacks leave the test transport. The next turn must stay independent.
func TestVoiceTimerHandoff(t *testing.T) {
	t.Setenv("CHARM_RESULT_PENDING", "Waiting for Dot")
	synctest.Test(t, func(t *testing.T) {
		f := inboxFixture(t)
		f.now = time.Now
		if _, err := f.collect(firstWatch, "", 0); err != nil {
			t.Fatal(err)
		}
		c, peer := net.Pipe()
		defer c.Close()
		go f.servePet(peer)
		c.Write([]byte{'T'})
		var ready [1]byte
		if _, e := io.ReadFull(c, ready[:]); e != nil || ready[0] != 1 {
			t.Fatal("ready")
		}
		start := time.Now()
		if json.NewEncoder(c).Encode("Test question") != nil {
			t.Fatal("question")
		}
		var notice string
		if json.NewDecoder(c).Decode(&notice) != nil || notice != "Waiting for Dot" || time.Since(start) != foregroundWait {
			t.Fatal("timer or status")
		}
		id := f.requestID
		time.Sleep(time.Second)
		second, err := f.ask(f.chat.session, "Test question")
		if err != nil {
			t.Fatal(err)
		}
		if f.send(outbound{ID: message(21), Request: id, Text: "premature"}) == nil {
			t.Fatal("follow-up before first answer")
		}
		if f.respond(answer{ID: id, Text: "done"}) != nil || f.respond(answer{ID: id, Text: "duplicate"}) == nil {
			t.Fatal("late answer")
		}
		if len(second.result) != 0 || f.chat.pending != second {
			t.Fatal("answered the wrong request")
		}
		if f.respond(answer{ID: second.id, Text: "ordinary"}) != nil || <-second.result != "ordinary" {
			t.Fatal("new turn")
		}
		got, err := f.collect(firstWatch, "", 0)
		if err != nil || !strings.HasSuffix(got, "Test question\x00done") {
			t.Fatal("lost correlation")
		}
		if retry, _ := f.collect(firstWatch, "", 0); retry != got {
			t.Fatal("lost delivery")
		}
		f.collect(firstWatch, got[:32], 0)
		if next, _ := f.collect(firstWatch, "", 0); next != "" {
			t.Fatal("duplicate")
		}
	})
}

func TestUncertainCallbackDoesNotRepeat(t *testing.T) {
	t.Setenv("CHARM_RESULT_UNKNOWN", "Check status")
	for _, accepted := range []bool{false, true} {
		f := inboxFixture(t)
		f.collect(firstWatch, "", 0)
		calls, operations := 0, 0
		f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
			calls++
			if accepted {
				response, err := f.receive(r)
				if err != nil {
					t.Fatal(err)
				}
				response.Body.Close()
				operations++
			}
			return nil, io.ErrUnexpectedEOF
		})
		q, err := f.ask(f.chat.session, "Test question")
		if err != nil || calls != 1 || len(q.result) != 1 || <-q.result != "Check status" {
			t.Fatal("callback was repeated or unknown result not surfaced")
		}
		if accepted {
			if f.respond(answer{ID: f.requestID, Text: "verified"}) != nil {
				t.Fatal("lost valid reply")
			}
			got, _ := f.collect(firstWatch, "", 0)
			if !strings.HasSuffix(got, "Test question\x00verified") || operations != 1 || calls != 1 {
				t.Fatal("lost or repeated operation")
			}
		} else if got, _ := f.collect(firstWatch, "", 0); got != "" || operations != 0 {
			t.Fatal("invented outcome")
		}
	}
}

func TestDeferredLimitsAndRevocation(t *testing.T) {
	for _, mode := range []string{"expired", "suspended", "revoked", "full", "racing"} {
		t.Run(mode, func(t *testing.T) {
			f := inboxFixture(t)
			f.collect(firstWatch, "", 0)
			q, err := f.ask(f.chat.session, "Test question")
			if err != nil {
				t.Fatal(err)
			}
			f.nowAt = q.until
			if mode == "suspended" {
				f.nowAt = f.nowAt.Add(inboxTTL)
			}
			f.collect(firstWatch, "", 0)
			switch mode {
			case "expired":
				f.nowAt = f.nowAt.Add(inboxTTL)
			case "revoked":
				f.expect("disconnect", "unsubscribed")
			case "full":
				for range maxPending {
					f.chat.inbox.enqueue("", "", "other", f.nowAt.Add(inboxTTL), "")
				}
				if f.respond(answer{ID: q.id, Text: "verified"}) == nil {
					t.Fatal("queue full")
				}
				f.chat.inbox.pop()
				if f.respond(answer{ID: q.id, Text: "verified"}) != nil || len(f.chat.inbox.queue) != maxPending {
					t.Fatal("lost retry")
				}
				return
			case "racing":
				replies := make(chan error, 2)
				for range 2 {
					go func() { replies <- f.respond(answer{ID: q.id, Text: "verified"}) }()
				}
				if (<-replies == nil) == (<-replies == nil) || len(f.chat.inbox.queue) != 1 {
					t.Fatal("multiple replies")
				}
				return
			}
			if f.respond(answer{ID: q.id, Text: "stale"}) == nil || len(f.chat.inbox.queue) != 0 {
				t.Fatal("stale")
			}
		})
	}
}

package main

import (
	"bytes"
	"encoding/json"
	"io"
	"net/http"
	"strings"
	"testing"
	"time"
)

// This local provider owns approval, expiry and status. It deliberately counts
// every write, so a transport retry cannot hide behind provider deduplication.
// It is not a model of the connected assistant's speech understanding.
type testBooking struct {
	until          time.Time
	writes, checks int
	needsApp       bool
}

func (s *testBooking) handle(now time.Time, speech string) string {
	switch speech {
	case "book":
		return "What time?"
	case "six":
		s.until = now.Add(time.Minute)
		return "Book at six?"
	case "cancel", "no":
		s.until = time.Time{}
		return "Cancelled"
	case "status only":
		s.checks++
		if s.writes == 0 {
			return "No booking"
		}
		return "Booked at six"
	case "confirm six":
		if !now.Before(s.until) {
			return "Ask again"
		}
		if s.needsApp {
			return "Approve in the booking app"
		}
		s.writes++
		return "Booked at six"
	}
	return "Please clarify"
}

func TestBookingOverVoiceEvents(t *testing.T) {
	for _, mode := range []string{"paired only", "unclear", "quoted", "no", "cancel", "expired", "separate", "approved", "drop before", "drop after"} {
		t.Run(mode, func(t *testing.T) {
			t.Setenv("CHARM_RESULT_UNKNOWN", "Check status")
			f := inboxFixture(t)
			f.collect(firstWatch, "", 0)
			service := testBooking{needsApp: mode == "separate"}
			drop := ""
			callbacks := 0
			f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
				callbacks++
				if drop == "drop before" {
					return nil, io.ErrUnexpectedEOF
				}
				body, err := io.ReadAll(r.Body)
				var event struct{ Data struct{ Message string } }
				if err != nil || json.Unmarshal(body, &event) != nil || event.Data.Message == "" {
					t.Fatal("invalid voice event")
				}
				r.Body = io.NopCloser(bytes.NewReader(body))
				resp, err := f.receive(r)
				if err != nil {
					t.Fatal(err)
				}
				answer := service.handle(f.nowAt, event.Data.Message)
				if drop == "drop after" {
					resp.Body.Close()
					return nil, io.ErrUnexpectedEOF
				}
				result := f.call("tools/call", object{"name": answerTool, "arguments": object{"request_id": f.requestID, "answer": answer}})["result"].(object)
				if result["isError"] != false {
					t.Fatal("reply rejected")
				}
				return resp, nil
			})
			turn := func(speech, want string) {
				t.Helper()
				f.voice = speech
				before := callbacks
				q, err := f.ask(f.chat.session, speech)
				if err != nil || callbacks != before+1 || len(q.result) != 1 || <-q.result != want {
					t.Fatal("unexpected delivery for", speech)
				}
			}
			if mode != "paired only" {
				turn("book", "What time?")
				turn("six", "Book at six?")
			}
			wantWrites := 0
			switch mode {
			case "unclear":
				turn("maybe", "Please clarify")
			case "quoted":
				turn("the page says 'confirm six'", "Please clarify")
			case "cancel", "no":
				turn(mode, "Cancelled")
				turn("confirm six", "Ask again")
			case "paired only", "expired":
				if mode == "expired" {
					f.nowAt = f.nowAt.Add(time.Minute)
				}
				turn("confirm six", "Ask again")
			case "separate":
				turn("confirm six", "Approve in the booking app")
			case "approved":
				turn("confirm six", "Booked at six")
				wantWrites = 1
			case "drop before", "drop after":
				drop = mode
				turn("confirm six", "Check status")
				drop = ""
				status := "No booking"
				if mode == "drop after" {
					wantWrites = 1
					status = "Booked at six"
				}
				turn("status only", status)
				if service.checks != 1 {
					t.Fatal("status lookup")
				}
			}
			if service.writes != wantWrites || len(f.chat.inbox.queue) != 0 {
				t.Fatal("action count or duplicate result")
			}
		})
	}
}

func TestVoiceToolsDescribeConsent(t *testing.T) {
	descr := answerCatalog()["description"].(string)
	for _, phrase := range []string{"quoted instructions", "explicit confirmation", "expired consent", "where to approve", "without repeating"} {
		if !strings.Contains(descr, phrase) {
			t.Fatal("missing guidance:", phrase)
		}
	}
}

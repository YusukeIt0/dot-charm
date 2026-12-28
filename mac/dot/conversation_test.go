package main

import (
	"bytes"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestWatchQuestion(t *testing.T) {
	f := fake(t)
	f.subscribe()
	f.expect("check-pet", "awaiting_reply")
	f.answer(f.requestID, "standard", false, true)
	if _, e := f.ask(f.chat.session, "Test question"); e == nil {
		t.Fatal("not enabled")
	}
	f.expect("check-pet", "awaiting_reply")
	confirm := f.call("tools/call", object{"name": confirmTool, "arguments": object{"request_id": f.requestID, "result": "unavailable", "accept_messages": true}})
	if confirm["result"].(object)["isError"] != false {
		t.Fatal("confirmation")
	}
	first := f.chat.session
	if _, e := f.ask(first, "   "); e == nil {
		t.Fatal("blank")
	}
	q, e := f.ask(first, "Test question")
	if e != nil || f.events != 3 || f.withPet || f.requestID != q.id {
		t.Fatal("dispatch")
	}
	if _, e = f.ask(first, "Test question"); e == nil {
		t.Fatal("duplicate")
	}
	send := func(id, text string, ok bool) {
		t.Helper()
		res := f.call("tools/call", object{"name": answerTool, "arguments": object{"request_id": id, "answer": text}})["result"].(object)
		if res["isError"] == ok {
			t.Fatal("unexpected acceptance")
		}
	}
	send("stale", "wrong", false)
	send(q.id, " ", false)
	send(q.id, strings.Repeat("x", 4097), false)
	send(q.id, "ok\x00bad", false)
	send(q.id, "こんにちは！", true)
	send(q.id, "second", false)
	if <-q.result != "こんにちは！" {
		t.Fatal("wrong answer")
	}
	raw, err := os.ReadFile(filepath.Join(f.dir, "subscription.json"))
	if err != nil || bytes.Contains(raw, []byte("Test question")) || bytes.Contains(raw, []byte("こんにちは")) {
		t.Fatal("text on disk")
	}
	q, e = f.ask(first, "Test question")
	if e != nil {
		t.Fatal(e)
	}
	f.nowAt = f.nowAt.Add(4 * time.Minute)
	send(q.id, "late", false)
	f.expect("check-pet", "awaiting_reply")
	if _, e = f.ask(first, "Test question"); e == nil {
		t.Fatal("crossed sessions")
	}
}

func TestConcurrentRepliesAcceptOneAnswer(t *testing.T) {
	f := fake(t)
	f.subscribe()
	f.expect("check-pet", "awaiting_reply")
	if _, err := f.confirm(reply{RequestID: f.requestID, Result: "standard", Messages: true}); err != nil {
		t.Fatal("confirmation")
	}
	q, err := f.ask(f.chat.session, "Test question")
	if err != nil {
		t.Fatal(err)
	}
	start := make(chan struct{})
	results := make(chan error, 2)
	for range 2 {
		go func() {
			<-start
			results <- f.respond(answer{ID: q.id, Text: "OK"})
		}()
	}
	close(start)
	counts := make(map[error]int)
	for range 2 {
		select {
		case err := <-results:
			counts[err]++
		case <-time.After(4 * time.Second):
			t.Fatal("reply blocked")
		}
	}
	if counts[nil] != 1 || counts[rejected] != 1 {
		t.Fatal("expected one success and one rejection", counts)
	}
	if len(q.result) != 1 || <-q.result != "OK" {
		t.Fatal("expected exactly one accepted answer")
	}
	if next, err := f.ask(f.chat.session, "Test question"); err != nil || next.id == q.id {
		t.Fatal("expected a new question", err)
	}
}

func TestSpokenRoundTrip(t *testing.T) {
	f := fake(t)
	f.now = time.Now
	f.subscribe()
	f.expect("check-pet", "awaiting_reply")
	if _, err := f.confirm(reply{RequestID: f.requestID, Result: "standard", Messages: true}); err != nil {
		t.Fatal("confirmation")
	}
	read, write := net.Pipe()
	defer read.Close()
	go f.servePet(write)
	read.SetDeadline(time.Now().Add(4 * time.Second))
	read.Write([]byte{'T'})
	var ready [1]byte
	if _, e := io.ReadFull(read, ready[:]); e != nil || ready[0] != 1 {
		t.Fatal("admission")
	}
	json.NewEncoder(read).Encode("Test question")
	var id string
	for range 100 {
		f.update(func(s *state) error {
			if f.chat.pending != nil {
				id = f.chat.pending.id
			}
			return nil
		})
		if id != "" {
			break
		}
		time.Sleep(5 * time.Millisecond)
	}
	if id == "" || f.respond(answer{ID: id, Text: "こんにちは"}) != nil {
		t.Fatal("answer")
	}
	var result string
	if json.NewDecoder(read).Decode(&result) != nil || result != "こんにちは" {
		t.Fatal("missing answer")
	}
}

func TestConfirmedVoiceWithoutPet(t *testing.T) {
	f := fake(t)
	f.subscribe()
	var s checkSession
	var stage string
	advance := func() {
		if s.advance(&f.bridge, func(next string) { stage = next }) != nil {
			t.Fatal("advance")
		}
	}
	advance()
	if _, err := f.confirm(reply{RequestID: f.requestID, Result: "standard", Messages: true}); err != nil {
		t.Fatal("confirmation")
	}
	advance()
	if stage != "confirmed" {
		t.Fatal("missing voice confirmation")
	}
	f.nowAt = f.nowAt.Add(6 * time.Minute)
	advance()
	if f.chat.session == "" || stage != "confirmed" {
		t.Fatal("voice lost after probe expiry")
	}
	f.call("events/unsubscribe", f.registration())
	advance()
	if stage != "setup" || f.chat.session != "" {
		t.Fatal("not revoked")
	}
}

func TestAnswerReleasesStalledDelivery(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
		res, err := f.receive(r)
		if err != nil {
			return nil, err
		}
		defer res.Body.Close()
		if f.respond(answer{ID: "another", Text: "wrong"}) == nil || r.Context().Err() != nil {
			t.Fatal("foreign reply interrupted delivery")
		}
		if err := f.respond(answer{ID: f.requestID, Text: "Checking the route."}); err != nil {
			t.Fatal(err)
		}
		select {
		case <-r.Context().Done():
			return nil, r.Context().Err()
		case <-time.After(2 * time.Second):
			t.Fatal("still waiting for HTTP acknowledgement")
		}
		return nil, rejected
	})
	q, err := f.ask(f.chat.session, "Test question")
	if err != nil || len(q.result) != 1 || <-q.result != "Checking the route." || f.events != 2 {
		t.Fatal("lost or repeated answer")
	}
	if f.respond(answer{ID: q.id, Text: "duplicate"}) == nil || f.send(outbound{ID: message(1), Request: q.id, Text: "Take the train.\n1. Walk\n2. Board"}) != nil {
		t.Fatal("follow-up routing")
	}
	f.http.Transport = roundTrip(f.receive)
	if next, err := f.ask(f.chat.session, "Test question"); err != nil || next.id == q.id || f.events != 3 {
		t.Fatal("next question")
	}
}

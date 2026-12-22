package main

import (
	"bytes"
	"fmt"
	"io"
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

var firstWatch = [32]byte{7}

func inboxFixture(t *testing.T) *receiver {
	t.Helper()
	f := fake(t)
	f.subscribe()
	f.expect("check-pet", "awaiting_reply")
	res := f.call("tools/call", object{"name": confirmTool, "arguments": object{"request_id": f.requestID, "result": "standard", "accept_messages": true}})["result"].(object)
	if res["isError"] != false || !strings.Contains(fmt.Sprint(res["content"]), f.requestID) {
		t.Fatal("no connection ID")
	}
	return f
}
func message(n int) string { return fmt.Sprintf("fee1f00d-0000-4000-8000-%012x", n) }
func TestFollowUpWhileAnotherQuestionPending(t *testing.T) {
	f := inboxFixture(t)
	id := f.requestID
	if f.send(outbound{ID: message(0), Connection: id, Text: "news"}) == nil {
		t.Fatal("watch never enrolled")
	}
	f.collect(firstWatch, "", 0)
	q, e := f.ask(f.chat.session, "Test question")
	if e != nil {
		t.Fatal(e)
	}
	m := outbound{ID: message(1), Request: q.id, Text: "progress"}
	if f.send(m) == nil {
		t.Fatal("no first answer")
	}
	if f.respond(answer{ID: q.id, Text: "first"}) != nil || f.respond(answer{ID: q.id, Text: "duplicate"}) == nil {
		t.Fatal("first answer")
	}
	next, e := f.ask(f.chat.session, "Test question")
	if e != nil {
		t.Fatal(e)
	}
	for range 2 {
		r := f.call("tools/call", object{"name": sendTool, "arguments": m})["result"].(object)
		if r["isError"] != false {
			t.Fatal("follow-up rejected")
		}
	}
	if f.chat.pending != next || len(next.result) != 0 || len(f.chat.inbox.queue) != 1 {
		t.Fatal("crossed or duplicated")
	}
	edited := m
	edited.Text = "conflict"
	if f.send(edited) == nil {
		t.Fatal("conflicting retry")
	}
	if f.send(outbound{ID: message(2), Connection: id, Text: "independent"}) != nil {
		t.Fatal("new message")
	}
	body, e := f.collect(firstWatch, "", 0)
	if e != nil || !strings.HasSuffix(body, "Test question\x00progress") || body[32:64] == strings.Repeat("0", 32) {
		t.Fatal("wrong context")
	}
	if replay, _ := f.collect(firstWatch, "", 0); replay != body {
		t.Fatal("lost before ack")
	}
	if _, e = f.collect([32]byte{8}, body[:32], 0); e == nil {
		t.Fatal("foreign ack")
	}
	if _, e = f.collect(firstWatch, body[:32], 0); e != nil {
		t.Fatal(e)
	}
	f.collect(firstWatch, body[:32], 0)
	if f.send(m) != nil || len(f.chat.inbox.queue) != 1 {
		t.Fatal("redelivered after ack")
	}
	b, e := f.collect(firstWatch, "", 0)
	if e != nil || b[32:] != strings.Repeat("0", 32)+"\x00independent" {
		t.Fatal("invented question")
	}
	raw, err := os.ReadFile(filepath.Join(f.dir, "subscription.json"))
	if err != nil || bytes.Contains(raw, []byte("independent")) || bytes.Contains(raw, []byte("progress")) {
		t.Fatal("persisted content")
	}
	f.nowAt = f.nowAt.Add(inboxTTL)
	m.ID = message(3)
	if f.send(m) == nil {
		t.Fatal("expired origin")
	}
	f.nowAt = f.nowAt.Add(inboxTTL)
	if body, e = f.collect(firstWatch, "", 0); e != nil || body != "" {
		t.Fatal("expired message")
	}
}
func TestInboxValidationAndSession(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	id := f.requestID
	for _, a := range []object{
		{"message_id": message(1), "connection_id": id, "request_id": nil, "text": "x"},
		{"message_id": message(1), "request_id": "", "text": "x"},
		{"message_id": message(1), "connection_id": id, "request_id": "x", "text": "x"},
		{"message_id": message(1), "connection_id": id, "text": "\x00"},
		{"message_id": message(1), "connection_id": "stale", "text": "x"},
		{"message_id": "invalid", "connection_id": id, "text": "x"},
		{"message_id": message(1), "connection_id": id, "text": strings.Repeat("a", 4097)},
	} {
		if f.call("tools/call", object{"name": sendTool, "arguments": a})["result"].(object)["isError"] != true {
			t.Fatal("bad message accepted")
		}
	}
	for n := 0; n <= maxPending; n++ {
		if (f.send(outbound{ID: message(n), Connection: id, Text: "sample"}) == nil) != (n < maxPending) {
			t.Fatal("capacity", n)
		}
	}
	f.expect("check-pet", "awaiting_reply")
	if _, e := f.collect(firstWatch, "", 0); e == nil {
		t.Fatal("disconnected read")
	}
	if _, err := f.confirm(reply{RequestID: f.requestID, Result: "standard", Messages: true}); err != nil {
		t.Fatal("reconnect")
	}
	if body, e := f.collect([32]byte{8}, "", 0); e != nil || body != "" {
		t.Fatal("old queue")
	}
	if f.send(outbound{ID: message(45), Connection: id, Text: "old"}) == nil {
		t.Fatal("old connection")
	}
}
func TestInboxSocketWake(t *testing.T) {
	f := inboxFixture(t)
	read, write := net.Pipe()
	defer read.Close()
	read.SetDeadline(time.Now().Add(4 * time.Second))
	go f.servePet(write)
	if _, e := read.Write(append([]byte{'I'}, firstWatch[:]...)); e != nil {
		t.Fatal(e)
	}
	for range 100 {
		f.mu.Lock()
		ready := f.chat.inbox.changed != nil
		f.mu.Unlock()
		if ready {
			break
		}
		time.Sleep(5 * time.Millisecond)
	}
	if f.send(outbound{ID: message(1), Connection: f.requestID, Text: "news"}) != nil {
		t.Fatal("not listening")
	}
	body, e := io.ReadAll(read)
	if e != nil || len(body) != 73 || body[3] != 69 || string(body[68:]) != "\x00news" {
		t.Fatal("long poll did not wake", e)
	}
}

func TestConcurrentInboxAndRevocation(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	m := outbound{ID: message(12), Connection: f.requestID, Text: "one"}
	errs := make(chan error, 8)
	for range 8 {
		go func() { errs <- f.send(m) }()
	}
	for range 8 {
		if e := <-errs; e != nil {
			t.Fatal(e)
		}
	}
	if len(f.chat.inbox.queue) != 1 {
		t.Fatal("duplicate admission")
	}
	original, _ := f.collect(firstWatch, "", 0)
	f.nowAt = f.nowAt.Add(inboxTTL)
	m.Text = "after the receipt window"
	if e := f.send(m); e != nil {
		t.Fatal(e)
	}
	f.collect(firstWatch, original[:32], 0)
	next, _ := f.collect(firstWatch, "", 0)
	if next == "" || next[:32] == original[:32] {
		t.Fatal("stale acknowledgement")
	}
	f.local("disconnect")
	if _, e := f.collect(firstWatch, "", 0); e == nil || len(f.chat.inbox.queue) != 0 {
		t.Fatal("unsubscribed")
	}
}

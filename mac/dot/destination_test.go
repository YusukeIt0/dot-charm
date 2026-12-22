package main

import (
	"bytes"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

// Exercise the MCP surface as a caller without the previous connection result.
// The test receiver is the only component that can see the posted challenge.
func (f *receiver) destinationTool(name string, args any, success bool) string {
	f.t.Helper()
	res := f.call("tools/call", object{"name": name, "arguments": args})["result"].(object)
	if res["isError"] != !success {
		f.t.Fatal("unexpected tool result", name)
	}
	return fmt.Sprint(res["content"])
}

func proof(id string) object {
	return object{"request_id": id, "accept_messages": true, "result": "ok"}
}

func TestDestinationAfterDotRestart(t *testing.T) {
	f := inboxFixture(t)
	connection, session := f.requestID, f.chat.session
	if _, err := f.collect(firstWatch, "", 0); err != nil {
		t.Fatal(err)
	}
	q, err := f.ask(session, "Test question")
	if err != nil {
		t.Fatal(err)
	}
	if f.send(outbound{ID: message(1), Connection: connection, Text: "queued"}) != nil {
		t.Fatal("existing inbox")
	}
	before, _ := f.collect(firstWatch, "", 0)
	image := append([]byte(nil), f.atlas...)
	f.nowAt = f.nowAt.Add(6 * time.Minute) // The setup probe is no longer on disk.
	calls := f.events
	response := f.destinationTool(recheckTool, object{}, true)
	challenge := f.requestID
	if challenge == connection || challenge == q.id || f.events != calls+1 || f.withPet || strings.Contains(response, challenge) || strings.Contains(response, connection) {
		t.Fatal("routing information or unexpected callback")
	}
	if f.send(outbound{ID: message(2), Connection: challenge, Text: "wrong"}) == nil {
		t.Fatal("challenge used as destination")
	}
	f.destinationTool(recheckTool, object{}, false)
	for _, bad := range []object{proof("invalid"), proof(connection), proof(q.id), {"request_id": challenge, "result": "ok"}, {"request_id": challenge, "result": "standard", "accept_messages": true}, {"request_id": challenge, "result": "ok", "accept_messages": true, "sheet": object{}}} {
		if strings.Contains(f.destinationTool(confirmTool, bad, false), connection) {
			t.Fatal("disclosed destination")
		}
	}
	if f.events != calls+1 {
		t.Fatal("duplicate check")
	}
	receipt := f.destinationTool(confirmTool, proof(challenge), true)
	if !strings.Contains(receipt, "connection_id "+connection) {
		t.Fatal("wrong destination")
	}
	f.destinationTool(confirmTool, proof(challenge), false)
	f.destinationTool(recheckTool, object{}, false)
	if session != f.chat.session || !bytes.Equal(image, f.atlas) || f.chat.inbox.watch != firstWatch {
		t.Fatal("changed session, Pet or watch")
	}
	if again, _ := f.collect(firstWatch, "", 0); again != before {
		t.Fatal("replaced queue")
	}
	f.collect(firstWatch, before[:32], 0)
	if body, _ := f.collect(firstWatch, "", 0); body != "" {
		t.Fatal("unsolicited message")
	}
	_, suffix, ok := strings.Cut(receipt, "connection_id ")
	if !ok {
		t.Fatal("missing route")
	}
	recovered := strings.Fields(suffix)[0]
	f.destinationTool(sendTool, object{"connection_id": recovered, "message_id": message(2), "text": "authorized update"}, true)
	got, _ := f.collect(firstWatch, "", 0)
	if !strings.HasSuffix(got, "\x00authorized update") || len(f.chat.inbox.queue) != 1 {
		t.Fatal("recovered send")
	}
	raw, e := os.ReadFile(filepath.Join(f.dir, "subscription.json"))
	if e != nil || bytes.Contains(raw, []byte(connection)) || bytes.Contains(raw, []byte(challenge)) {
		t.Fatal("persisted routing material")
	}
}

func TestDestinationDoesNotInterruptVoiceOrPet(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	q, e := f.ask(f.chat.session, "Test question")
	if e != nil {
		t.Fatal(e)
	}
	if f.refreshPet() != nil {
		t.Fatal("pet check")
	}
	petID := f.requestID
	f.destinationTool(recheckTool, object{}, true)
	f.destinationTool(confirmTool, proof(f.requestID), true)
	if f.chat.pending != q || f.refresh.id != petID || f.refresh.phase != "fetchPet" {
		t.Fatal("interrupted work")
	}
	f.destinationTool(confirmTool, object{"request_id": petID, "result": "standard"}, true)
	if f.respond(answer{ID: q.id, Text: "ordinary"}) != nil || <-q.result != "ordinary" || len(f.chat.inbox.queue) != 0 {
		t.Fatal("voice result lost")
	}
}

func TestDestinationRequiresLiveWatch(t *testing.T) {
	f := fake(t)
	f.destinationTool(recheckTool, object{}, false)
	f = inboxFixture(t)
	f.destinationTool(recheckTool, object{}, false)
	f.collect(firstWatch, "", 0)
	for _, args := range []any{nil, []any{}, object{"url": "untrusted"}, object{"request_id": "stale"}, object{"connection_id": "other"}} {
		f.destinationTool(recheckTool, args, false)
	}
	if f.events != 1 {
		t.Fatal("unexpected callback")
	}
	for _, mode := range []string{"expired", "new connection", "disconnected", "replaced", "revoked"} {
		t.Run(mode, func(t *testing.T) {
			f := inboxFixture(t)
			f.collect(firstWatch, "", 0)
			if mode == "revoked" {
				f.code = http.StatusGone
				f.destinationTool(recheckTool, object{}, true) // Queued before revocation.
				f.expect("status", "unsubscribed")
				return
			}
			f.destinationTool(recheckTool, object{}, true)
			id := f.requestID
			switch mode {
			case "expired":
				f.nowAt = f.nowAt.Add(5 * time.Minute)
			case "new connection":
				f.expect("check-pet", "awaiting_reply")
				f.destinationTool(confirmTool, object{"request_id": f.requestID, "result": "standard", "accept_messages": true}, true)
				f.collect(firstWatch, "", 0)
			case "disconnected":
				f.expect("disconnect", "unsubscribed")
			case "replaced":
				f.nowAt = f.nowAt.Add(5 * time.Minute)
				f.destinationTool(recheckTool, object{}, true)
			}
			f.destinationTool(confirmTool, proof(id), false)
			if mode == "replaced" {
				f.destinationTool(confirmTool, proof(f.requestID), true)
			}
		})
	}
}

func TestConcurrentDestinationChecks(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	response := make(chan error, 2)
	var callbacks sync.WaitGroup
	for range 2 {
		go func() { response <- f.requestDestination(nil, &callbacks) }()
	}
	one, two := <-response, <-response
	callbacks.Wait()
	if (one == nil) == (two == nil) || f.events != 2 {
		t.Fatal("repeated callback")
	}
	id := f.requestID
	for range 2 {
		go func() { _, err := f.confirm(reply{RequestID: id, Result: "ok", Messages: true}); response <- err }()
	}
	if (<-response == nil) == (<-response == nil) {
		t.Fatal("reused confirmation")
	}
}

func TestDestinationDisconnectedDuringCallback(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
		response, err := f.receive(r)
		f.expect("disconnect", "unsubscribed")
		return response, err
	})
	f.destinationTool(recheckTool, object{}, true) // Only local admission is known here.
	f.destinationTool(confirmTool, proof(f.requestID), false)
}

func TestDestinationConfirmationBeforeAcknowledgement(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	connection := f.requestID
	f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
		response, err := f.receive(r)
		receipt := f.destinationTool(confirmTool, proof(f.requestID), true)
		if !strings.Contains(receipt, "connection_id "+connection) {
			t.Fatal("no proof")
		}
		return response, err
	})
	result := f.destinationTool(recheckTool, object{}, true)
	if strings.Contains(result, connection) || strings.Contains(result, f.requestID) {
		t.Fatal("confirmation leaked to requesting caller")
	}
	f.http.Transport = roundTrip(f.receive)
	f.nowAt = f.nowAt.Add(30 * time.Second)
	f.destinationTool(recheckTool, object{}, true)
}

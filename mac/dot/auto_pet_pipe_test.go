package main

import (
	"bytes"
	"encoding/json"
	"io"
	"net/http"
	"regexp"
	"sync"
	"testing"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

// A valid but slow automatic download must not hold the shared MCP pipe
// or overwrite a manual refresh that completes while it is in flight.
func TestAutoPetSharedPipeAndManualPriority(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	f.nowAt = f.nowAt.Add(31 * time.Minute)
	session := f.chat.session
	f.sheet = syntheticPet(t)
	started, release := make(chan struct{}, 1), make(chan struct{})
	unblock := sync.OnceFunc(func() { close(release) })
	f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
		if r.Method == http.MethodGet {
			started <- struct{}{}
			<-release
		}
		return f.receive(r)
	})

	input, writer := io.Pipe()
	reader, output := io.Pipe()
	done := make(chan error, 1)
	go func() { done <- f.serve(input, output); output.Close() }()
	defer writer.Close()
	defer reader.Close()
	defer unblock()
	encoder, decoder := json.NewEncoder(writer), json.NewDecoder(reader)
	call := func(id int, name string, args object) string {
		t.Helper()
		var r struct {
			ID     int
			Result *struct {
				IsError bool
				Content []struct{ Text string }
			}
		}
		if encoder.Encode(object{"jsonrpc": "2.0", "id": id, "method": "tools/call",
			"params": object{"name": name, "arguments": args}}) != nil ||
			decoder.Decode(&r) != nil || r.ID != id || r.Result == nil ||
			r.Result.IsError || len(r.Result.Content) == 0 {
			t.Fatal("unexpected tool response", id)
		}
		return r.Result.Content[0].Text
	}
	turn := func(id int, text string) string {
		t.Helper()
		q, err := f.ask(session, "Test question")
		if err != nil {
			t.Fatal(err)
		}
		reply := call(id, answerTool, object{"request_id": q.id, "answer": text})
		if len(q.result) != 1 || <-q.result != text {
			t.Fatal("voice reply missing or changed", id)
		}
		return reply
	}
	match := regexp.MustCompile(`request_id ([A-Za-z0-9_-]+)`).FindStringSubmatch(turn(1, "first"))
	if match == nil {
		t.Fatal("no automatic Pet check offered after the first answer")
	}
	// Bound regressions in both the serial dispatcher and the subscription lock.
	timer := time.AfterFunc(3*time.Second, unblock)
	defer timer.Stop()
	call(2, confirmTool, object{"request_id": match[1], "result": "pet",
		"profile_pet_id": "sample", "sheet_pet_id": "sample",
		"sheet": object{"file_id": "file_test", "download_url": "https://files.oaiusercontent.com/private-sample"}})
	select {
	case <-started:
	case <-time.After(2 * time.Second):
		t.Fatal("automatic download did not start")
	}
	turn(3, "second")
	if err := f.refreshPet(); err != nil {
		t.Fatal("manual refresh blocked", err)
	}
	call(4, confirmTool, object{"request_id": f.requestID, "result": "standard"})
	if f.refreshState() != "petWaiting" || !timer.Stop() {
		t.Fatal("automatic download held up the next turn or manual refresh")
	}

	unblock()
	writer.Close()
	select {
	case err := <-done: // The server waits for the outstanding download before exit.
		if err != nil {
			t.Fatal(err)
		}
	case <-time.After(3 * time.Second):
		t.Fatal("MCP server did not finish")
	}
	if f.downloads != 1 || f.chat.session != session || !bytes.Equal(f.atlas, pet.Standard()) {
		t.Fatal("late automatic result displaced the manual Pet or session")
	}
}

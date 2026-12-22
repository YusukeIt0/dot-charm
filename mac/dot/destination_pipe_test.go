package main

import (
	"encoding/json"
	"io"
	"net/http"
	"testing"
	"time"
)

// Use one long-lived MCP pipe, as in the embedded tunnel. An event can be
// delivered before the callback returns its HTTP response.
func TestDestinationSlowWebhookSharedPipe(t *testing.T) {
	f := inboxFixture(t)
	f.collect(firstWatch, "", 0)
	q, err := f.ask(f.chat.session, "Test question")
	if err != nil {
		t.Fatal(err)
	}
	challenge := make(chan string, 1)
	release := make(chan struct{})
	f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
		resp, err := f.receive(r)
		challenge <- f.requestID
		<-release
		return resp, err
	})
	input, writer := io.Pipe()
	reader, output := io.Pipe()
	done := make(chan error, 1)
	go func() { done <- f.serve(input, output); output.Close() }()
	defer func() {
		close(release)
		writer.Close()
		reader.Close()
		select {
		case <-done:
		case <-time.After(3 * time.Second):
			t.Error("server did not stop")
		}
	}()
	encoder, decoder := json.NewEncoder(writer), json.NewDecoder(reader)
	call := func(id int, name string, args object) {
		t.Helper()
		result := make(chan bool, 1)
		go func() {
			var r struct {
				ID     int
				Result *struct{ IsError bool }
			}
			ok := encoder.Encode(object{"jsonrpc": "2.0", "id": id, "method": "tools/call", "params": object{"name": name, "arguments": args}}) == nil &&
				decoder.Decode(&r) == nil && r.ID == id && r.Result != nil && !r.Result.IsError
			result <- ok
		}()
		select {
		case ok := <-result:
			if !ok {
				t.Fatal("unexpected tool response", id)
			}
		case <-time.After(2 * time.Second):
			t.Fatal("webhook blocked shared pipe", id)
		}
	}
	call(1, recheckTool, object{})
	var id string
	select {
	case id = <-challenge:
	case <-time.After(2 * time.Second):
		t.Fatal("missing callback")
	}
	call(2, answerTool, object{"request_id": q.id, "answer": "ordinary"})
	if len(q.result) != 1 || <-q.result != "ordinary" {
		t.Fatal("voice result delayed")
	}
	call(3, confirmTool, proof(id))
	call(4, sendTool, object{"connection_id": f.chat.inbox.connection, "text": "permitted update", "message_id": message(9)})
	if len(f.chat.inbox.queue) != 1 {
		t.Fatal("missing delivery")
	}
}

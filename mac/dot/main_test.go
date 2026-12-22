package main

import (
	"bufio"
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	tunnel "github.com/openai/tunnel-client"
	mock "github.com/openai/tunnel-client/testsupport/mocktunnelservice"
)

func TestCredentials(t *testing.T) {
	valid := credentials{"tunnel_" + strings.Repeat("a", 20), "sk-" + strings.Repeat("b", 40)}
	data, _ := json.Marshal(valid)
	for _, input := range []string{string(data), string(data) + " {}\n", "{}\n", strings.Repeat("x", 5000) + "\n", strings.Replace(string(data), "sk-", "sk-admin-", 1) + "\n"} {
		if _, e := readPair(bufio.NewReader(strings.NewReader(input))); e == nil {
			t.Fatal("accepted malformed pair")
		}
	}
	if got, err := readPair(bufio.NewReader(strings.NewReader(string(data) + "\n"))); err != nil || got != valid {
		t.Fatal("missing pair")
	}
}

func TestFreshCheckEachSession(t *testing.T) {
	f := fake(t)
	var stages []string
	var s checkSession
	advance := func() {
		t.Helper()
		if s.advance(&f.bridge, func(stage string) { stages = append(stages, stage) }) != nil {
			t.Fatal("unexpected error")
		}
	}
	advance()
	f.subscribe()
	advance()
	first := f.requestID
	advance()
	f.answer(first, "ok", false, true)
	advance()
	advance()
	if strings.Join(stages, ",") != "setup,waiting,enableVoice" || f.events != 1 {
		t.Fatal(stages)
	}
	s = checkSession{}
	advance()
	if stages[len(stages)-1] != "waiting" || first == f.requestID || f.events != 2 {
		t.Fatal("cached proof")
	}
	f.answer(first, "ok", false, false)
	f.nowAt = f.nowAt.Add(6 * time.Minute)
	if s.advance(&f.bridge, func(string) { t.Fatal("false confirmation") }) == nil {
		t.Fatal("timeout missed")
	}
}

// Exercise the actual SDK and the custom event method over the in-process
// transport. No live account or network outside the loopback mock is used.
func TestEmbeddedTunnel(t *testing.T) {
	const id = "tunnel_sdktestaaaaaaaaaaaaaaaaaaaaaaaaa"
	const key = "local-test"
	cmd := mock.CommandResponse{
		Command: mock.NewCommand("discover", json.RawMessage(`{"jsonrpc":"2.0","id":"e1","method":"events/list","params":{}}`), nil),
		ExpectedResponses: []mock.ExpectedResponse{{RequestID: "discover", Assert: func(tb testing.TB, r mock.ReceivedResponse) {
			if r.ResponseCode != 200 || !strings.Contains(string(r.JSONResponse), eventName) {
				tb.Error("event discovery failed")
			}
		}}},
	}
	files := mock.CommandResponse{
		Command: mock.NewCommand("tools", json.RawMessage(`{"jsonrpc":"2.0","id":"t1","method":"tools/list","params":{}}`), nil),
		ExpectedResponses: []mock.ExpectedResponse{{RequestID: "tools", Assert: func(tb testing.TB, r mock.ReceivedResponse) {
			if r.ResponseCode != 200 || !strings.Contains(string(r.JSONResponse), recheckTool) || !strings.Contains(string(r.JSONResponse), "openai/fileParams") || !strings.Contains(string(r.JSONResponse), "profile_pet_id") {
				tb.Error("tool or file parameter missing from embedded tunnel")
			}
		}}},
	}
	service := mock.NewMockTunnelService(mock.WithAPIKey(key), mock.WithTunnelID(id), mock.WithInitializationPhaseCommandsWithoutSessionHeaders(), mock.WithCommandResponses(cmd, files))
	service.Start(t)
	f := fake(t)
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	stages := make(chan string, 4)
	stopped := make(chan error, 1)
	go func() {
		stopped <- f.run(ctx, tunnel.Config{TunnelID: id, APIKey: key, ControlPlaneBaseURL: service.BaseURL().String(), LogWriter: io.Discard, PollTimeout: 20 * time.Millisecond}, func(s string) { stages <- s })
	}()
	select {
	case s := <-stages:
		if s != "setup" {
			t.Fatal("reported a reply without a subscription")
		}
	case <-ctx.Done():
		t.Fatal("no poll")
	case <-stopped:
		t.Fatal("exited before readiness")
	}
	if err := service.WaitUntilIdle(ctx); err != nil {
		t.Fatal(err)
	}
	cancel()
	select {
	case <-stopped:
	case <-time.After(6 * time.Second):
		t.Fatal("did not stop")
	}
}

func TestRejectedTunnelKey(t *testing.T) {
	out := make(pollRejection, 1)
	for _, text := range []string{`msg="poll failed; backing off" status_code=503 error_message="other status_code=401 here"`, `msg="other" status_code=401`} {
		out.Write([]byte(text))
		if len(out) > 0 {
			t.Fatal("unrelated failure classified as rejected key")
		}
	}
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { w.WriteHeader(http.StatusUnauthorized) }))
	defer server.Close()
	f := fake(t)
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	var stages []string
	_ = f.run(ctx, tunnel.Config{TunnelID: "tunnel_sdktestaaaaaaaaaaaaaaaaaaaaaaaaa", APIKey: "local-test", ControlPlaneBaseURL: server.URL, PollTimeout: 20 * time.Millisecond}, func(s string) { stages = append(stages, s) })
	if strings.Join(stages, ",") != "keyRejected" {
		t.Fatalf("missing explicit rejection: %v", stages)
	}
}

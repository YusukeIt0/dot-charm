package main

import (
	"context"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/http/httptrace"
	"sync/atomic"
	"testing"
	"testing/synctest"
	"time"
)

// Use the actual HTTP transport for both a failed dial and a dropped response.
// Only the local TLS test server receives these sample events.
func TestVoiceDeliveryBoundary(t *testing.T) {
	t.Setenv("CHARM_RESULT_UNKNOWN", "Check status")
	for _, mode := range []string{"retry dial", "lost acknowledgement", "server error"} {
		t.Run(mode, func(t *testing.T) {
			f := inboxFixture(t)
			var dials, events atomic.Int32
			service := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				if _, err := io.Copy(io.Discard, r.Body); err != nil {
					t.Error("request body")
					return
				}
				events.Add(1)
				switch mode {
				case "lost acknowledgement":
					panic(http.ErrAbortHandler)
				case "server error":
					w.WriteHeader(503)
				default:
					w.WriteHeader(200)
				}
			}))
			defer service.Close()
			f.http = client()
			tr := f.http.Transport.(*http.Transport)
			tr.TLSClientConfig = service.Client().Transport.(*http.Transport).TLSClientConfig.Clone()
			tr.TLSClientConfig.ServerName = "example.com"
			tr.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
				if dials.Add(1) == 1 && mode == "retry dial" {
					return nil, io.ErrUnexpectedEOF
				}
				var d net.Dialer
				return d.DialContext(ctx, "tcp", service.Listener.Addr().String())
			}
			q, err := f.ask(f.chat.session, "Test question")
			if err != nil || events.Load() != 1 {
				t.Fatal("wrong event count", events.Load(), err)
			}
			if mode == "retry dial" {
				if dials.Load() != 2 || f.respond(answer{ID: q.id, Text: "received"}) != nil || len(q.result) != 1 || <-q.result != "received" {
					t.Fatal("dial recovery")
				}
			} else if dials.Load() != 1 || len(q.result) != 1 || <-q.result != "Check status" {
				t.Fatal("repeated or unreported action")
			}
		})
	}
}

func TestVoiceDialFailure(t *testing.T) {
	for _, revoke := range []bool{false, true} {
		synctest.Test(t, func(t *testing.T) {
			f := inboxFixture(t)
			f.collect(firstWatch, "", 0)
			attempts := 0
			f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
				attempts++
				httptrace.ContextClientTrace(r.Context()).GetConn("example.com")
				if revoke {
					f.expect("disconnect", "unsubscribed")
				}
				return nil, io.ErrUnexpectedEOF
			})
			start := time.Now()
			q, err := f.ask(f.chat.session, "Test question")
			if q != nil || err == nil || f.chat.pending != nil || len(f.chat.inbox.origins) != 0 {
				t.Fatal("unsent voice request treated as delivered")
			}
			if revoke && attempts != 1 || !revoke && (attempts != 3 || time.Since(start) != 3*time.Second) {
				t.Fatal("unbounded or stale retry", attempts)
			}
		})
	}
}

package main

import (
	"context"
	"encoding/json"
	"errors"
	"strings"
	"testing"
	"time"

	"tailscale.com/ipn/ipnstate"
	"tailscale.com/tailcfg"
	"tailscale.com/tailcfg/nodecap"
)

type fixture struct {
	status    *ipnstate.Status
	feature   *tailcfg.QueryFeatureResponse
	queries   int
	lock      ipnstate.TailnetLockStatus
	lockErr   error
	lockReads int
}

func (f *fixture) StatusWithoutPeers(context.Context) (*ipnstate.Status, error) {
	if f.status == nil {
		return nil, errors.New("private data")
	}
	return f.status, nil
}
func (f *fixture) TailnetLockStatus(context.Context) (*ipnstate.TailnetLockStatus, error) {
	f.lockReads++
	if f.lockErr != nil {
		return nil, f.lockErr
	}
	return &f.lock, nil
}

func (f *fixture) QueryFeature(_ context.Context, key string) (*tailcfg.QueryFeatureResponse, error) {
	if key != "funnel" {
		panic("unexpected feature")
	}
	f.queries++
	if f.feature == nil {
		return nil, errors.New("private data")
	}
	return f.feature, nil
}

func TestBrowser(t *testing.T) {
	if !browserLink("https://login.tailscale.com/a/example") {
		t.Fatal("expected a browser action")
	}
	for _, s := range []string{"", "http://login.tailscale.com/", "https://example.invalid/", "file:///tmp/file", "https://login.tailscale.com.example.org/", "https://user@login.tailscale.com/", "https://login.tailscale.com:8080/", "https://login.tailscale.com/\n", "https://login.tailscale.com/\\bad"} {
		if browserLink(s) {
			t.Error("unexpected browser action")
		}
	}
}
func TestSteps(t *testing.T) {
	now := time.Now()
	var s setup
	node := new(fixture)
	check := func(want string) {
		t.Helper()
		got := s.inspect(context.Background(), node, now)
		payload, _ := json.Marshal(got)
		if strings.Contains(string(payload), "private data") {
			t.Fatal("private data in status")
		}
		if got.State != want || (got.Link != "") != (want == "permission" || want == "signin") {
			t.Fatalf("want %s, got %s", want, got.State)
		}
	}
	check("offline")
	st := &ipnstate.Status{BackendState: "Starting"}
	node.status = st
	check("checking")
	st.BackendState = "NeedsLogin"
	st.AuthURL = "https://invalid.test/"
	check("unavailable")
	st.AuthURL = "https://login.tailscale.com/a/example"
	check("signin")
	st.BackendState = "NeedsMachineAuth"
	check("approval")
	if node.queries != 0 {
		t.Fatal("queried before sign-in")
	}
	st.AuthURL = ""
	st.BackendState = "Running"
	check("checking")
	st.Self = &ipnstate.PeerStatus{}
	check("retry")
	now = now.Add(time.Minute)
	node.feature = &tailcfg.QueryFeatureResponse{Text: "private data"}
	check("admin")
	now = now.Add(time.Minute)
	node.feature.URL = "https://login.tailscale.com/f/example"
	check("permission")
	check("permission")
	if node.queries != 3 {
		t.Fatal("repeated request")
	}
	now = now.Add(time.Minute)
	node.feature.Complete = true
	check("checking")
	st.Self.CapMap = tailcfg.NodeCapMap{nodecap.HTTPS: {}, nodecap.Funnel: {}, nodecap.FunnelPorts + "?ports=443": {}}
	check("checking")
	st.CertDomains = []string{"example.ts.net"}
	check("ready")
	delete(st.Self.CapMap, nodecap.Funnel)
	node.feature = nil
	check("retry")
	st.BackendState = "Stopped"
	check("offline")
}

func TestFreshSetupRechecksPermission(t *testing.T) {
	var s setup
	node := &fixture{status: &ipnstate.Status{BackendState: "Running", Self: &ipnstate.PeerStatus{CapMap: tailcfg.NodeCapMap{nodecap.HTTPS: {}, nodecap.Funnel: {}, nodecap.FunnelPorts + "?ports=8443": {}}}, CertDomains: []string{"example.ts.net"}}, feature: &tailcfg.QueryFeatureResponse{URL: "https://malformed.test/"}}
	if s.inspect(context.Background(), node, time.Now()).State != "admin" {
		t.Fatal("port 443 required")
	}
}

func TestNewUserWithoutStandaloneClient(t *testing.T) {
	t.Setenv("PATH", t.TempDir())
	now := time.Now()
	var s setup
	node := &fixture{status: &ipnstate.Status{BackendState: "NeedsLogin", AuthURL: "https://login.tailscale.com/a/example"}}
	if got := s.inspect(t.Context(), node, now); got.State != "signin" || got.Link != node.status.AuthURL || node.lockReads != 0 || node.queries != 0 {
		t.Fatal("expected the embedded node's sign-in page before enrollment")
	}
	node.status = &ipnstate.Status{BackendState: "Running", Self: &ipnstate.PeerStatus{}}
	node.feature = &tailcfg.QueryFeatureResponse{URL: "https://login.tailscale.com/f/example"}
	if got := s.inspect(t.Context(), node, now); got.State != "permission" || node.queries != 1 {
		t.Fatal("unlocked user should advance without a signing prompt")
	}
}

func TestSignatureBeforeFunnel(t *testing.T) {
	now := time.Now()
	var s setup
	st := &ipnstate.Status{Self: &ipnstate.PeerStatus{CapMap: tailcfg.NodeCapMap{nodecap.HTTPS: {}, nodecap.Funnel: {}, nodecap.FunnelPorts + "?ports=443": {}}}, CertDomains: []string{"example.ts.net"}}
	node := &fixture{status: st, lock: ipnstate.TailnetLockStatus{Enabled: true}}
	check := func(want string, queries int) {
		t.Helper()
		got := s.inspect(t.Context(), node, now)
		if got.State != want || node.queries != queries || want != "permission" && got.Link != "" {
			t.Fatalf("expected %s/%d queries, got %s/%d", want, queries, got.State, node.queries)
		}
		now = now.Add(2 * time.Second)
	}
	for _, backend := range []string{"Starting", "NeedsMachineAuth", "Running"} {
		st.BackendState = backend
		check("signature", 0)
	}
	node.lockErr = errors.New("private diagnostic")
	check("unknown", 0)
	node.lockErr = nil
	node.lock.NodeKeySigned = true
	check("ready", 0)
	delete(st.Self.CapMap, nodecap.Funnel)
	node.feature = &tailcfg.QueryFeatureResponse{URL: "https://login.tailscale.com/f/example"}
	check("permission", 1)
	node.lock.NodeKeySigned = false
	check("signature", 1)
	node.feature = &tailcfg.QueryFeatureResponse{}
	node.lock.NodeKeySigned = true
	check("admin", 2)
	st.BackendState = "NeedsMachineAuth"
	node.lock = ipnstate.TailnetLockStatus{}
	check("approval", 2)
}

type interruptedNode struct {
	*fixture
	statusFailures, lockFailures int
	reads                        int
}

func (n *interruptedNode) StatusWithoutPeers(ctx context.Context) (*ipnstate.Status, error) {
	n.reads++
	if n.statusFailures > 0 {
		n.statusFailures--
		return nil, context.DeadlineExceeded
	}
	return n.fixture.StatusWithoutPeers(ctx)
}

func (n *interruptedNode) TailnetLockStatus(ctx context.Context) (*ipnstate.TailnetLockStatus, error) {
	if n.lockFailures > 0 {
		n.lockFailures--
		return nil, context.DeadlineExceeded
	}
	return n.fixture.TailnetLockStatus(ctx)
}

func readyNode() *interruptedNode {
	return &interruptedNode{fixture: &fixture{status: &ipnstate.Status{
		BackendState: "Running", CertDomains: []string{"watch.example.ts.net"},
		Self: &ipnstate.PeerStatus{CapMap: tailcfg.NodeCapMap{nodecap.HTTPS: {}, nodecap.Funnel: {}, nodecap.FunnelPorts + "?ports=443": {}}},
	}}}
}

func TestInterruptedProbe(t *testing.T) {
	for _, tc := range []struct {
		name  string
		fail  func(*interruptedNode)
		want  string
		reads int
	}{
		{"status", func(n *interruptedNode) { n.statusFailures = 1 }, "ready", 2},
		{"lock", func(n *interruptedNode) { n.lockFailures = 1 }, "ready", 2},
		{"offline", func(n *interruptedNode) { n.statusFailures = 3 }, "offline", 2},
		{"unknown", func(n *interruptedNode) { n.lockFailures = 3 }, "unknown", 2},
		{"revoked", func(n *interruptedNode) { n.lock.Enabled = true }, "signature", 1},
		{"revoked after timeout", func(n *interruptedNode) { n.lockFailures = 1; n.lock.Enabled = true }, "signature", 2},
		{"stopped", func(n *interruptedNode) { n.status.BackendState = "Stopped" }, "offline", 1},
		{"lost access", func(n *interruptedNode) { delete(n.status.Self.CapMap, nodecap.Funnel) }, "retry", 1},
	} {
		t.Run(tc.name, func(t *testing.T) {
			var s setup
			n := readyNode()
			if s.inspect(t.Context(), n, time.Now()).State != "ready" {
				t.Fatal("setup")
			}
			n.reads = 0
			tc.fail(n)
			if got := s.inspect(t.Context(), n, time.Now()); got.State != tc.want || n.reads != tc.reads {
				t.Fatalf("got %s after %d reads, want %s after %d", got.State, n.reads, tc.want, tc.reads)
			}
		})
	}
}

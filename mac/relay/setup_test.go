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
	status  *ipnstate.Status
	feature *tailcfg.QueryFeatureResponse
	queries int
}

func (f *fixture) StatusWithoutPeers(context.Context) (*ipnstate.Status, error) {
	if f.status == nil {
		return nil, errors.New("private data")
	}
	return f.status, nil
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

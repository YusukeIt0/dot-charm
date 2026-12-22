package main

import (
	"context"
	"encoding/json"
	"net/url"
	"strings"
	"time"

	"tailscale.com/ipn"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/tailcfg"
)

type localNode interface {
	StatusWithoutPeers(context.Context) (*ipnstate.Status, error)
	TailnetLockStatus(context.Context) (*ipnstate.TailnetLockStatus, error)
	QueryFeature(context.Context, string) (*tailcfg.QueryFeatureResponse, error)
}
type event struct {
	Offer       uint32 `json:"offer,omitempty"`
	WatchUpdate string `json:"watchUpdate,omitempty"`
	Percent     int    `json:"percent,omitempty"`
	State       string `json:"state"`
	Watch       string `json:"watch,omitempty"`
	Pet         string `json:"pet,omitempty"`
	Link        string `json:"link,omitempty"`
}

// Send only links returned by the embedded client's own control plane.
// Never forward SDK error text, DNS names or account metadata to the UI.
func browserLink(raw string) bool {
	u, err := url.Parse(raw)
	return err == nil && u.Scheme == "https" && u.Host == "login.tailscale.com" &&
		u.User == nil && strings.HasPrefix(u.Path, "/") && !strings.ContainsAny(raw, "\\\r\n\t")
}

type setup struct {
	ready, readFailed bool
	lastQuery         time.Time
	permission        event
	waitingSince      time.Time
}

func (s *setup) inspect(ctx context.Context, node localNode, now time.Time) event {
	// Bound both reads by the existing poll deadline. Only retry an
	// inconclusive local read while connected. Never reuse a permission.
	first := ctx
	if s.ready {
		var cancel context.CancelFunc
		first, cancel = context.WithTimeout(ctx, 4*time.Second)
		defer cancel()
	}
	e := s.inspectOnce(first, node, now)
	if s.ready && s.readFailed && ctx.Err() == nil {
		select {
		case <-ctx.Done():
		case <-time.After(200 * time.Millisecond):
			e = s.inspectOnce(ctx, node, now)
		}
	}
	s.ready = e.State == "ready"
	return e
}

func (s *setup) inspectOnce(ctx context.Context, node localNode, now time.Time) event {
	s.readFailed = false
	st, err := node.StatusWithoutPeers(ctx)
	if err != nil || st == nil {
		s.readFailed = true
		s.lastQuery = time.Time{}
		return event{State: "offline"}
	}
	// A node can already be Running and have HTTPS/Funnel capabilities
	// while its peers still reject it. Check the embedded node itself.
	switch st.BackendState {
	case "Starting", "NeedsMachineAuth", "Running":
		lock, err := node.TailnetLockStatus(ctx)
		if err != nil || lock == nil {
			s.readFailed = true
			s.lastQuery = time.Time{}
			return event{State: "unknown"}
		}
		if lock.Enabled && !lock.NodeKeySigned {
			s.lastQuery = time.Time{}
			return event{State: "signature"}
		}
	}
	if st.BackendState != "Running" {
		s.lastQuery = time.Time{}
		switch {
		case st.BackendState == "NeedsMachineAuth":
			return event{State: "approval"}
		case st.AuthURL != "":
			if !browserLink(st.AuthURL) {
				return event{State: "unavailable"}
			}
			return event{State: "signin", Link: st.AuthURL}
		case st.BackendState == "Stopped":
			return event{State: "offline"}
		}
		return event{State: "checking"}
	}
	if st.Self == nil {
		return event{State: "checking"}
	}
	if ipn.CheckFunnelAccess(443, st.Self) == nil && len(st.CertDomains) > 0 {
		s.lastQuery = time.Time{}
		return event{State: "ready"}
	}
	// A browser redirect or QueryFeature.Complete alone is not proof of access.
	// Recheck the live capabilities even while waiting for an administrator.
	if s.lastQuery.IsZero() || now.Sub(s.lastQuery) >= time.Minute {
		s.lastQuery = now
		info, err := node.QueryFeature(ctx, "funnel")
		switch {
		case err != nil || info == nil:
			s.permission = event{State: "retry"}
		case info.Complete:
			s.permission = event{State: "checking"}
		case browserLink(info.URL):
			s.permission = event{State: "permission", Link: info.URL}
		default:
			s.permission = event{State: "admin"}
		}
	}
	return s.permission
}

func observe(ctx context.Context, node localNode, refresh <-chan struct{}, out *json.Encoder, publish func(event) event, prepare func(func(int)) error) error {
	prepared, failed := false, false
	var last event
	var s setup
	for {
		now := time.Now()
		poll, stop := context.WithTimeout(ctx, 8*time.Second)
		next := s.inspect(poll, node, now)
		stop()
		if ctx.Err() != nil {
			return nil
		}
		if next.State == "checking" {
			if s.waitingSince.IsZero() {
				s.waitingSince = now
			}
			if now.Sub(s.waitingSince) > 30*time.Second {
				next = event{State: "unknown"}
			}
		} else {
			s.waitingSince = time.Time{}
		}
		// Wait for network approval. Cached models skip the progress screen.
		if next.State == "ready" && !prepared {
			if !failed {
				err := prepare(func(n int) { _ = out.Encode(event{State: "preparing", Percent: n}) })
				if ctx.Err() != nil {
					return nil
				}
				if err == nil {
					prepared = true
					continue
				}
				failed = true
			}
			next = event{State: "modelError"}
		}
		next = publish(next)
		if last != next {
			if err := out.Encode(next); err != nil {
				return err
			}
			last = next
		}
		delay := 2 * time.Second
		if next.State == "ready" {
			delay = 4 * time.Second
			switch next.WatchUpdate {
			case "watchConnecting", "watchUpdating", "watchRestarting":
				delay = time.Second
			}
		}
		if next.State == "offline" {
			delay = 15 * time.Second
		}
		select {
		case <-ctx.Done():
			return nil
		case <-refresh:
			failed = false
			s = setup{ready: s.ready}
			last = event{}
		case <-time.After(delay):
		}
	}
}

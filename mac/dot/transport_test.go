package main

import (
	"context"
	"errors"
	"io"
	"net"
	"net/netip"
	"testing"
	"testing/synctest"
	"time"
)

func TestAddressFallback(t *testing.T) {
	v6 := netip.MustParseAddr("2606:4700:4700::1111")
	v6b := netip.MustParseAddr("2606:4700:4700::1001")
	v4 := netip.MustParseAddr("1.1.1.1")
	v4b := netip.MustParseAddr("1.0.0.1")
	private := netip.MustParseAddr("::ffff:192.168.1.1")
	for _, tc := range []struct {
		name   string
		ips    []netip.Addr
		winner netip.Addr
		stall  bool
	}{
		{"IPv6 stalls", []netip.Addr{v6, v6b, private, v4}, v4, true},
		{"IPv4 stalls", []netip.Addr{v4, v4b, v6}, v6, true},
		{"one family stalls", []netip.Addr{v4, private, v4b}, v4b, true},
		{"fast refusal", []netip.Addr{v4, v6}, v6, false},
		{"first success", []netip.Addr{v6, v4}, v6, false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			synctest.Test(t, func(t *testing.T) {
				a, b := net.Pipe()
				defer a.Close()
				defer b.Close()
				started := time.Now()
				calls := make(chan netip.Addr, len(tc.ips))
				got, err := connectPublic(t.Context(), "tcp", tc.ips, func(ctx context.Context, network, address string) (net.Conn, error) {
					target := netip.MustParseAddrPort(address)
					calls <- target.Addr()
					if network != "tcp" || target.Port() != 443 {
						t.Error("unexpected target")
					}
					if target.Addr() == tc.winner {
						return a, nil
					}
					if tc.stall {
						<-ctx.Done()
					}
					return nil, rejected
				})
				synctest.Wait()
				if err != nil || got != a {
					t.Fatal("fallback failed", err)
				}
				want := time.Duration(0)
				if tc.stall {
					want = 250 * time.Millisecond
				}
				if time.Since(started) != want {
					t.Fatal("wrong delay", time.Since(started))
				}
				if len(calls) == 0 || <-calls != tc.ips[0] {
					t.Fatal("lost first candidate")
				}
				if tc.ips[0] != tc.winner && (len(calls) == 0 || <-calls != tc.winner) {
					t.Fatal("wrong fallback")
				}
				if len(calls) != 0 {
					t.Fatal("unexpected extra attempt")
				}
			})
		})
	}
}

func TestAddressFailureAndFiltering(t *testing.T) {
	ips := []netip.Addr{netip.MustParseAddr("127.0.0.1"), netip.MustParseAddr("::ffff:10.0.0.1"), netip.MustParseAddr("169.254.1.2"), netip.MustParseAddr("fc00::1")}
	fail := func(_ context.Context, _, addr string) (net.Conn, error) {
		if addr != "1.1.1.1:443" && addr != "1.0.0.1:443" {
			t.Error("unexpected address", addr)
		}
		return nil, rejected
	}
	for _, set := range [][]netip.Addr{nil, ips, append(ips, netip.MustParseAddr("1.1.1.1"), netip.MustParseAddr("1.0.0.1"))} {
		if c, e := connectPublic(t.Context(), "tcp", set, fail); c != nil || !errors.Is(e, rejected) {
			t.Fatal("expected rejection")
		}
	}
}

func TestAddressCancellation(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		ctx, cancel := context.WithTimeout(t.Context(), time.Millisecond)
		defer cancel()
		ips := []netip.Addr{netip.MustParseAddr("1.1.1.1"), netip.MustParseAddr("1.0.0.1")}
		c, e := connectPublic(ctx, "tcp", ips, func(ctx context.Context, _, addr string) (net.Conn, error) {
			if addr != "1.1.1.1:443" {
				t.Error("dial after cancellation")
			}
			<-ctx.Done()
			return nil, ctx.Err()
		})
		if c != nil || !errors.Is(e, context.DeadlineExceeded) {
			t.Fatal("deadline not honored", e)
		}
	})
}

func TestAddressLateSuccessClosesUnusedSocket(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		a, peer := net.Pipe()
		defer peer.Close()
		b, other := net.Pipe()
		defer other.Close()
		ips := []netip.Addr{netip.MustParseAddr("1.1.1.1"), netip.MustParseAddr("1.0.0.1")}
		c, e := connectPublic(t.Context(), "tcp", ips, func(ctx context.Context, _, addr string) (net.Conn, error) {
			if addr == "1.1.1.1:443" {
				<-ctx.Done()
				return a, nil
			}
			return b, nil
		})
		if c != b || e != nil {
			t.Fatal("second connection did not win")
		}
		defer c.Close()
		synctest.Wait()
		if _, err := peer.Read(make([]byte, 1)); err != io.EOF {
			t.Fatal("losing connection was kept open")
		}
	})
}

func TestAddressSimultaneousSuccess(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		a, x := net.Pipe()
		b, y := net.Pipe()
		defer x.Close()
		defer y.Close()
		ready := make(chan struct{})
		ips := []netip.Addr{netip.MustParseAddr("1.1.1.1"), netip.MustParseAddr("1.0.0.1")}
		c, err := connectPublic(t.Context(), "tcp", ips, func(_ context.Context, _, addr string) (net.Conn, error) {
			if addr == "1.1.1.1:443" {
				<-ready
				return a, nil
			}
			close(ready)
			return b, nil
		})
		if err != nil || (c != a && c != b) {
			t.Fatal("no winner", err)
		}
		defer c.Close()
		synctest.Wait()
		other := x
		if c == a {
			other = y
		}
		if _, err := other.Read(make([]byte, 1)); err != io.EOF {
			t.Fatal("extra connection still open")
		}
	})
}

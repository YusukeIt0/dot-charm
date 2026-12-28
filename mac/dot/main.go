// Command charm-dot owns one private tunnel while the host app is running.
// A closed input pipe ends the session, even if the parent crashes.
package main

import (
	"bufio"
	"context"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"syscall"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"
	tunnel "github.com/openai/tunnel-client"
)

type credentials struct{ TunnelID, APIKey string }

func readPair(input *bufio.Reader) (credentials, error) {
	var pair credentials
	line, err := input.ReadSlice('\n')
	if err != nil || len(line) > 2048 || json.Unmarshal(line, &pair) != nil ||
		!regexp.MustCompile(`^tunnel_[A-Za-z0-9_-]{16,128}$`).MatchString(pair.TunnelID) ||
		!regexp.MustCompile(`^sk-[A-Za-z0-9_-]{20,1000}$`).MatchString(pair.APIKey) ||
		strings.HasPrefix(pair.APIKey, "sk-admin-") {
		return credentials{}, rejected
	}
	return pair, nil
}

func hostRoot() (string, error) {
	base, err := os.UserConfigDir()
	if err != nil || !filepath.IsAbs(base) {
		return "", rejected
	}
	return filepath.Join(base, "Dot charm"), nil
}

func main() {
	syscall.Umask(0077)
	input := bufio.NewReader(os.Stdin)
	pair, err := readPair(input)
	root, rootErr := hostRoot()
	if err != nil || rootErr != nil {
		os.Exit(1)
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	commands := make(chan struct{}, 1)
	go func() {
		defer cancel()
		for {
			line, err := input.ReadSlice('\n')
			if err != nil || string(line) != "refresh-pet\n" {
				return
			}
			select {
			case commands <- struct{}{}:
			case <-ctx.Done():
				return
			}
		}
	}()
	// A different tunnel must never inherit a previous subscriber.
	slot := fmt.Sprintf("%x", sha256.Sum256([]byte(pair.TunnelID)))
	b := &bridge{commands: commands, dir: filepath.Join(root, "Dot", slot), now: time.Now, http: client()}
	if e := b.share(ctx, filepath.Join(root, "Network", "pet.sock")); e != nil {
		os.Exit(1)
	}
	cfg := tunnel.Config{TunnelID: pair.TunnelID, APIKey: pair.APIKey, LogWriter: io.Discard, PollTimeout: 10 * time.Second}
	if err := b.run(ctx, cfg, func(stage string) { fmt.Println(stage) }); err != nil {
		os.Exit(1)
	}
}

// The SDK and the MCP endpoint communicate over pipes in this process.
// stdout carries fixed status words only. No local HTTP server is opened.
func (b *bridge) run(ctx context.Context, cfg tunnel.Config, report func(string)) error {
	denied := make(pollRejection, 1)
	cfg.LogWriter = denied
	commands, send := io.Pipe()
	responses, reply := io.Pipe()
	defer commands.Close()
	defer reply.Close()
	done := make(chan struct{})
	go func() { defer close(done); _ = b.serve(commands, reply) }()
	runtime, err := tunnel.New(cfg, &mcp.IOTransport{Reader: responses, Writer: send})
	if err != nil {
		return rejected
	}
	if err = runtime.Start(ctx); err != nil {
		return rejected
	}
	defer func() {
		stop, cancel := context.WithTimeout(context.Background(), 3*time.Second)
		defer cancel()
		_ = runtime.Stop(stop)
	}()
	timer := time.NewTimer(50 * time.Second)
	defer timer.Stop()
	shutdown := runtime.Done()
	select {
	case <-ctx.Done():
		return nil
	case <-denied:
		report("keyRejected")
		return rejected
	case <-shutdown:
		return rejected
	case <-done:
		return rejected
	case <-timer.C:
		return rejected
	case <-runtime.Ready():
	}
	// Only an authenticated poll allows setup to continue. It does not
	// establish that a conversation has received or replied to an event.
	tick := time.NewTicker(time.Second)
	defer tick.Stop()
	var session checkSession
	for {
		if err := session.advance(b, report); err != nil {
			return err
		}
		select {
		case <-ctx.Done():
			return nil
		case <-denied:
			report("keyRejected")
			return rejected
		case <-shutdown:
			return rejected
		case <-done:
			return rejected
		case <-b.commands:
			report("fetchPet")
			session.refresh = ""
			if session.last != "confirmed" || b.refreshPet() != nil {
				report("petFailed")
			} else {
				session.refresh = "fetchPet"
			}
		case <-tick.C:
		}
	}
}

type checkSession struct{ last, refresh string }

// Ask once per explicit connection, including when a previous check
// succeeded. Never accept a previous run's pending or completed reply.
func (s *checkSession) advance(b *bridge, report func(string)) error {
	status, err := b.local("status")
	if err != nil {
		return err
	}
	next := "setup"
	if status != "unsubscribed" {
		switch s.last {
		case "", "setup":
			if result, e := b.local("check-pet"); e != nil || result != "awaiting_reply" {
				return rejected
			}
			next = "waiting"
		case "waiting":
			switch status {
			case "awaiting_reply":
				next = "waiting"
			case "replied_ok", "replied_pet", "replied_standard", "replied_unavailable":
				next = "confirmed"
				if err := b.update(func(s *state) error {
					if b.chat.session == "" {
						next = "enableVoice"
					}
					return nil
				}); err != nil {
					return err
				}
			default:
				return rejected
			}
		case "confirmed", "enableVoice":
			// Never resend a check or assume consent on a timer.
			next = s.last
		}
	}
	if next != "confirmed" {
		s.refresh = ""
	}
	if s.refresh != "" {
		status := b.refreshState()
		if status != s.refresh {
			report(status)
		}
		s.refresh = status
		if status != "fetchPet" && status != "petWaiting" {
			s.refresh = ""
		}
	}
	if next != s.last {
		report(next)
		s.last = next
	}
	return nil
}

// The embedded SDK exposes only Ready and Done. Its pinned slog text writer
// also receives the HTTP status of a failed poll. Consume just two fields
// in memory. Never store, print or forward the log line or the server text.
// Unknown formats fall back to ordinary connection failure.
type pollRejection chan struct{}

var logFields = regexp.MustCompile(`(?:^| )([a-zA-Z0-9_.-]+)=("(?:[^"\\]|\\.)*"|[^ "]+)`)

func (p pollRejection) Write(line []byte) (int, error) {
	poll, denied := false, false
	for _, field := range logFields.FindAllSubmatch(line, -1) {
		switch string(field[1]) {
		case "msg":
			poll = string(field[2]) == `"poll failed; backing off"`
		case "status_code":
			denied = string(field[2]) == "401"
		}
	}
	if poll && denied {
		select {
		case p <- struct{}{}:
		default:
		}
	}
	return len(line), nil
}

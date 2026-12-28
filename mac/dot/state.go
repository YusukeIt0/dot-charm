package main

import (
	"bytes"
	"crypto/rand"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"errors"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"time"
)

const eventName = "charm.connection_check"

type object = map[string]any

type bridge struct {
	dir  string
	http *http.Client
	now  func() time.Time

	// update holds mu for in-memory state and the directory flock for
	// subscription changes shared with other processes, in that order.
	mu       sync.Mutex
	fetching int
	owner    string
	atlas    []byte
	chat     conversation
	refresh  *petRefresh
	commands <-chan struct{}
}
type subscription struct {
	ID, URL                        string
	Key, Previous                  []byte
	Expires, Verified, RotateUntil time.Time
}
type probe struct {
	Challenge string
	WithPet   bool
	Messages  bool
	Until     time.Time
	Result    string
}
type state struct {
	Subscription *subscription
	Probe        *probe
	Atlas        []byte `json:"-"`
}

func randomID() string { return rand.Text() + rand.Text() }

// Keep one atomic, owner-only record per local user and private tunnel.
func (b *bridge) update(change func(*state) error) error {
	b.mu.Lock()
	defer b.mu.Unlock()
	if e := os.MkdirAll(b.dir, 0700); e != nil {
		return rejected
	}
	d, e := os.OpenFile(b.dir, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_DIRECTORY, 0)
	if e != nil {
		return rejected
	}
	defer d.Close()
	info, e := d.Stat()
	if e != nil || info.Mode().Perm()&0077 != 0 || info.Sys().(*syscall.Stat_t).Uid != uint32(os.Getuid()) {
		return rejected
	}
	if syscall.Flock(int(d.Fd()), syscall.LOCK_EX) != nil {
		return rejected
	}
	defer syscall.Flock(int(d.Fd()), syscall.LOCK_UN)
	name := filepath.Join(b.dir, "subscription.json")
	var s state
	dirty := false
	if fi, e := os.Lstat(name); e == nil {
		if !fi.Mode().IsRegular() || fi.Mode().Perm()&0077 != 0 || fi.Size() > 2<<20 {
			return rejected
		}
		data, e := os.ReadFile(name)
		if e != nil || json.Unmarshal(data, &s) != nil || s.Subscription == nil {
			return rejected
		}
		now := b.now()
		if !now.Before(s.Subscription.Expires) {
			s = state{}
			dirty = true
		}
		if s.Probe != nil && !now.Before(s.Probe.Until) {
			s.Probe = nil
			dirty = true
		}
		if sub := s.Subscription; sub != nil && sub.Previous != nil && !now.Before(sub.RotateUntil) {
			sub.Previous = nil
			dirty = true
		}
	} else if !errors.Is(e, os.ErrNotExist) {
		return rejected
	}
	if s.Subscription != nil && s.Subscription.ID == b.owner {
		s.Atlas = b.atlas
	} else {
		b.chat.stop()
		b.refresh = nil
		b.owner, b.atlas = "", nil
	}
	b.chat.inbox.prune(b.now())
	if q := b.chat.pending; q != nil && !b.now().Before(q.until) {
		b.chat.handoff(q, b.now(), false)
	}
	before, _ := json.Marshal(s)
	pending := s.Probe != nil && s.Probe.Result == ""
	var challenge string
	if pending {
		challenge = s.Probe.Challenge
	}
	err := change(&s)
	after, e := json.Marshal(s)
	if e != nil {
		return rejected
	}
	if !dirty && bytes.Equal(before, after) {
		return err
	}
	if s.Subscription == nil {
		b.chat.stop()
		b.refresh = nil
		b.owner, b.atlas = "", nil
		if e = os.Remove(name); e != nil && !errors.Is(e, os.ErrNotExist) {
			return rejected
		}
		return err
	}
	tmp, e := os.CreateTemp(b.dir, ".pending-")
	if e != nil {
		return rejected
	}
	defer os.Remove(tmp.Name())
	_, e = tmp.Write(after)
	if e == nil {
		e = tmp.Sync()
	}
	if closeErr := tmp.Close(); e != nil || closeErr != nil || os.Rename(tmp.Name(), name) != nil {
		return rejected
	}
	if s.Probe != nil && s.Probe.Result == "" {
		b.chat.stop()
		b.refresh = nil
	}
	if pending && err == nil && s.Probe != nil && s.Probe.Messages && s.Probe.Result != "" {
		b.chat.session = randomID()
		if s.Probe.WithPet {
			b.chat.nextPet = b.now().Add(petCheckInterval)
		}
		b.chat.inbox.connection = challenge
	}
	b.owner, b.atlas = s.Subscription.ID, s.Atlas
	return err
}

type registration struct {
	Name      string
	Arguments object
	Delivery  struct{ Mode, URL, Secret string }
	TTL       *int64 `json:"ttlMs"`
	Cursor    any
}

var callbackError = errors.New("callback rejected")

func (b *bridge) register(p registration, stop bool) (object, error) {
	d := p.Delivery
	if p.Name != eventName || len(p.Arguments) != 0 || p.Cursor != nil || d.Mode != "webhook" || !destination(d.URL, false) {
		return nil, rejected
	}
	result := object{}
	err := b.update(func(s *state) error {
		prev := s.Subscription
		if stop {
			if prev != nil && prev.URL == d.URL {
				*s = state{}
			}
			return nil
		}
		if prev != nil && prev.URL != d.URL {
			return rejected
		}
		if !strings.HasPrefix(d.Secret, "whsec_") || strings.ContainsAny(d.Secret, "\r\n") {
			return rejected
		}
		key, e := base64.StdEncoding.Strict().DecodeString(d.Secret[6:])
		if e != nil || len(key) < 24 || len(key) > 64 {
			return rejected
		}
		ttl := 24 * time.Hour
		if p.TTL != nil {
			if *p.TTL <= 0 {
				return rejected
			}
			if *p.TTL < ttl.Milliseconds() {
				ttl = time.Duration(*p.TTL) * time.Millisecond
			}
		}
		now := b.now()
		// One local owner, one event, no filters. A new URL must never
		// replace the current destination or inherit its pending check.
		sum := sha256.Sum256([]byte("dot-charm/private/" + eventName + "/" + d.URL))
		next := subscription{ID: "sub_" + hex.EncodeToString(sum[:16]), URL: d.URL, Key: key, Expires: now.Add(ttl)}
		if prev != nil {
			next.Verified = prev.Verified
			next.Previous, next.RotateUntil = prev.Previous, prev.RotateUntil
			if !bytes.Equal(prev.Key, key) {
				next.Previous, next.RotateUntil = prev.Key, now.Add(time.Minute)
				next.Verified = time.Time{}
			}
		}
		if next.Verified.IsZero() || !now.Before(next.Verified.Add(5*time.Minute)) {
			challenge := randomID()
			if err := b.post(&next, "msg_"+randomID(), object{"type": "verification", "challenge": challenge}, challenge); err != nil {
				if err == gone {
					*s = state{}
				}
				return callbackError
			}
			next.Verified = b.now()
		}
		if !b.now().Before(next.Expires) {
			return rejected
		}
		s.Subscription = &next
		result = object{"id": next.ID, "refreshBefore": next.Expires.UTC(), "cursor": nil, "truncated": false}
		return nil
	})
	return result, err
}

func (b *bridge) local(action string) (string, error) {
	status := "unsubscribed"
	err := b.update(func(s *state) error {
		if action == "disconnect" {
			*s = state{}
			return nil
		}
		if s.Subscription == nil {
			return nil
		}
		status = "subscribed"
		if action == "status" {
			if p := s.Probe; p != nil {
				status = "awaiting_reply"
				if p.Result != "" {
					status = "replied_" + p.Result
				}
			}
			return nil
		}
		if action != "check" && action != "check-pet" {
			return rejected
		}
		now := b.now()
		p := &probe{Challenge: randomID(), WithPet: action == "check-pet", Until: now.Add(5 * time.Minute)}
		id := "evt_" + randomID()
		data := object{"request_id": p.Challenge, "include_pet": p.WithPet}
		payload := object{"eventId": id, "name": eventName, "timestamp": now.UTC(), "data": data, "cursor": nil}
		s.Probe, s.Atlas = nil, nil
		if err := b.post(s.Subscription, id, payload, ""); err != nil {
			if err == gone {
				*s = state{}
			}
			return rejected
		}
		s.Probe = p
		status = "awaiting_reply"
		return nil
	})
	return status, err
}

type reply struct {
	Messages     bool   `json:"accept_messages"`
	RequestID    string `json:"request_id"`
	Result       string `json:"result"`
	ProfilePetID string `json:"profile_pet_id"`
	SheetPetID   string `json:"sheet_pet_id"`
	Sheet        *struct {
		URL    string `json:"download_url"`
		FileID string `json:"file_id"`
		MIME   string `json:"mime_type"`
		Name   string `json:"file_name"`
	} `json:"sheet"`
}

func (b *bridge) confirm(r reply) (string, error) {
	if handled, err := b.refreshReply(r); handled {
		return "", err
	}
	var connection string
	err := b.update(func(s *state) error {
		if check := b.chat.check; check != nil && check.id != "" && check.id == r.RequestID {
			if !b.now().Before(check.until) || !r.Messages || r.Result != "ok" || r.Sheet != nil || r.ProfilePetID != "" || r.SheetPetID != "" {
				return rejected
			}
			check.id = ""
			check.until = b.now().Add(30 * time.Second)
			connection = b.chat.inbox.connection
			return nil
		}
		p := s.Probe
		if p == nil || p.Challenge == "" || p.Challenge != r.RequestID || p.Result != "" {
			return rejected
		}
		if !p.WithPet && r.Result != "ok" {
			return rejected
		}
		atlas, err := b.readFace(r)
		if err != nil || !b.now().Before(p.Until) || !b.now().Before(s.Subscription.Expires) {
			return rejected
		}
		if atlas != nil {
			s.Atlas = atlas
		}
		p.Result = r.Result
		p.Messages = r.Messages
		p.Challenge = ""
		if r.Messages {
			connection = r.RequestID
		}
		return nil
	})
	if err != nil {
		return "", err
	}
	return connection, nil
}

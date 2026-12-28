package main

import (
	"crypto/sha256"
	"strings"
	"sync"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

// A manual check is scoped to the current live session, never serialized.
// The original speech permission and any in-flight question are independent.
type petRefresh struct {
	id, session, phase string
	until              time.Time
	sent               bool
}

func (b *bridge) refreshPet() error {
	var dest subscription
	p := &petRefresh{id: randomID(), phase: "fetchPet", until: b.now().Add(5 * time.Minute)}
	if err := b.update(func(s *state) error {
		if s.Subscription == nil || b.chat.session == "" || (b.refresh != nil && b.refresh.phase == "fetchPet" && b.now().Before(b.refresh.until)) {
			return rejected
		}
		dest = *s.Subscription
		p.session = b.chat.session
		b.chat.autoPet = nil // An explicit request supersedes even an in-flight download.
		if !b.chat.nextPet.IsZero() {
			b.chat.nextPet = b.now().Add(petCheckInterval)
		}
		b.refresh = p
		return nil
	}); err != nil {
		return err
	}
	id := "evt_" + randomID()
	err := b.post(&dest, id, object{"eventId": id, "name": eventName, "timestamp": b.now().UTC(), "cursor": nil,
		"data": object{"request_id": p.id, "include_pet": true}}, "")
	if err != nil {
		return b.update(func(s *state) error {
			if b.refresh == p && p.phase == "fetchPet" {
				p.phase = "petFailed"
				if err == gone {
					*s = state{}
				}
			}
			return nil
		})
	}
	return nil
}

func (b *bridge) refreshState() string {
	phase := "petFailed"
	if b.update(func(s *state) error {
		p := b.refresh
		if p != nil && b.chat.session == p.session {
			if p.phase == "fetchPet" && !b.now().Before(p.until) {
				p.phase = "petFailed"
			}
			phase = p.phase
		}
		return nil
	}) != nil {
		return "petFailed"
	}
	return phase
}

func validPetSource(r reply) bool {
	return r.Sheet != nil && strings.TrimSpace(r.Sheet.FileID) != "" &&
		strings.TrimSpace(r.ProfilePetID) != "" && len(r.ProfilePetID) <= 256 && r.ProfilePetID == r.SheetPetID
}

func (b *bridge) readFace(r reply) ([]byte, error) {
	switch r.Result {
	case "ok", "unavailable", "standard":
		if r.Sheet != nil || r.ProfilePetID != "" || r.SheetPetID != "" {
			return nil, rejected
		}
		if r.Result == "standard" {
			return pet.Standard(), nil
		}
		return nil, nil
	case "pet":
		// Matching IDs are the subscriber's assertions, not identity attestation.
		if !validPetSource(r) {
			return nil, rejected
		}
		atlas, err := b.download(r.Sheet.URL)
		if err == nil && len(atlas) == pet.Size {
			return atlas, nil
		}
	}
	return nil, rejected
}

// Network I/O stays outside the subscription lock during a manual refresh.
func (b *bridge) refreshReply(r reply) (bool, error) {
	var p *petRefresh
	if err := b.update(func(s *state) error {
		if b.refresh != nil && b.refresh.id == r.RequestID {
			p = b.refresh
			if p.phase != "fetchPet" || b.chat.session != p.session || !b.now().Before(p.until) {
				return rejected
			}
		}
		return nil
	}); err != nil {
		return true, err
	}
	if p == nil {
		return false, nil
	}
	pixels, err := b.readFace(r)
	return true, b.update(func(s *state) error {
		if b.refresh != p || p.phase != "fetchPet" || p.session != b.chat.session || !b.now().Before(p.until) {
			return rejected
		}
		if err != nil || pixels == nil {
			p.phase = "petFailed"
			return err
		}
		b.atlas, s.Atlas = pixels, pixels
		p.phase = "petWaiting"
		return nil
	})
}

// Only a fresh, authenticated watch request with its saved image digest
// completes a refresh. Serving bytes or a previous delivery cannot do it.
func (b *bridge) observeFace(saved []byte) {
	p := b.refresh
	if p == nil || p.phase != "petWaiting" || p.session != b.chat.session {
		return
	}
	digest := sha256.Sum256(b.atlas)
	if string(saved) != string(digest[:]) {
		p.sent = true
	} else if p.sent {
		p.phase = "petDone"
	} else {
		p.phase = "petSame"
	}
}

// Offer a check in the existing tool result only after a foreground answer.
// No timer, additional webhook or dependency on the subscriber following up.
// Caller holds the same lock as the question and the confirmed session.
const petCheckInterval = 30 * time.Minute

func (b *bridge) offerPetCheck() string {
	c, now := &b.chat, b.now()
	if c.nextPet.IsZero() || now.Before(c.nextPet) || c.session == "" {
		return ""
	}
	if p := b.refresh; p != nil && (p.phase == "petWaiting" || (p.phase == "fetchPet" && now.Before(p.until))) {
		return ""
	}
	if check := c.check; check != nil && check.id != "" && now.Before(check.until) {
		return ""
	}
	c.nextPet = now.Add(petCheckInterval)
	c.autoPet = &petRefresh{id: randomID(), session: c.session, until: now.Add(5 * time.Minute), phase: "fetchPet"}
	return c.autoPet.id
}

// Do not hold the state lock or the shared MCP pipe during a sheet download.
// The offer belongs to the conversation, never to the watch's message route.
func (b *bridge) queueAutoPet(r reply, callbacks *sync.WaitGroup) (bool, error) {
	var p *petRefresh
	err := b.update(func(s *state) error {
		c := &b.chat
		if c.autoPet == nil || c.autoPet.id != r.RequestID {
			return nil
		}
		p = c.autoPet
		if p.phase != "fetchPet" || p.session != c.session || !b.now().Before(p.until) {
			return rejected
		}
		if r.Result == "pet" {
			if !validPetSource(r) || !destination(r.Sheet.URL, true) {
				return rejected
			}
			p.phase = "downloading"
			return nil
		}
		atlas, e := b.readFace(r)
		if e != nil {
			return e
		}
		c.autoPet = nil
		if atlas != nil {
			b.atlas, s.Atlas = atlas, atlas
		}
		return nil
	})
	if err != nil || p == nil || r.Result != "pet" {
		return p != nil, err
	}
	callbacks.Go(func() {
		atlas, e := b.readFace(r)
		_ = b.update(func(s *state) error {
			if b.chat.autoPet == p && b.chat.session == p.session {
				b.chat.autoPet = nil
				if e == nil && atlas != nil && b.now().Before(p.until) {
					b.atlas, s.Atlas = atlas, atlas
				}
			}
			return nil
		})
	})
	return true, nil
}

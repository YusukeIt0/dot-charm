package main

import (
	"crypto/sha256"
	"strings"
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
		if r.Sheet == nil || strings.TrimSpace(r.Sheet.FileID) == "" || strings.TrimSpace(r.ProfilePetID) == "" ||
			len(r.ProfilePetID) > 256 || r.ProfilePetID != r.SheetPetID {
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

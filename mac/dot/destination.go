package main

import (
	"encoding/json"
	"time"
)

const recheckTool = "request_charm_connection"

func recheckCatalog() object {
	return object{"name": recheckTool,
		"description": "If you have an authorized independent update for the paired watch but lost the current connection_id, call once. Wait for the connection check in the subscribed conversation. Confirm it with confirm_charm_connection before deciding whether to send. Never use this to reroute a rejected message or bypass permission. No new pairing or Pet update.",
		"inputSchema": schema(object{}),
		"annotations": object{"readOnlyHint": false, "destructiveHint": false, "openWorldHint": true}}
}

// A check belongs to one in-memory conversation. Only the subscribed
// destination receives the challenge. Its caller receives no routing data.
type destinationCheck struct {
	id    string
	until time.Time
}

func (b *bridge) requestDestination(args json.RawMessage) error {
	var params map[string]json.RawMessage
	if len(args) > 0 && (json.Unmarshal(args, &params) != nil || params == nil || len(params) != 0) {
		return rejected
	}
	var dest subscription
	var check *destinationCheck
	challenge := randomID()
	if err := b.update(func(s *state) error {
		c := &b.chat
		if s.Subscription == nil || c.session == "" || c.inbox.connection == "" || c.inbox.watch == [32]byte{} {
			return rejected
		}
		now := b.now()
		// Coalesce repeated requests, including a brief cooldown after success.
		if c.check != nil && now.Before(c.check.until) {
			return rejected
		}
		check = &destinationCheck{id: challenge, until: now.Add(5 * time.Minute)}
		c.check = check
		dest = *s.Subscription
		return nil
	}); err != nil {
		return err
	}
	eventID := "evt_" + randomID()
	payload := object{"eventId": eventID, "name": eventName, "timestamp": b.now().UTC(), "cursor": nil,
		"data": object{"request_id": challenge, "include_pet": false}}
	// A confirmation may arrive before the webhook acknowledgement.
	err := b.post(&dest, eventID, payload, "")
	return b.update(func(s *state) error {
		if b.chat.check != check || !b.now().Before(check.until) {
			return rejected
		}
		if err == gone {
			*s = state{}
			return gone
		}
		if check.id == "" {
			return nil
		}
		// On an ambiguous transport failure keep the challenge usable until
		// expiry. Never replace the subscription or replay a pending update.
		return err
	})
}

package main

import (
	"bytes"
	"crypto/sha256"
	"image"
	"image/color"
	"image/png"
	"io"
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

// Use the watch's existing cache protocol. A partial inactive slot has
// no valid header and never supplies a digest after a simulated restart.
type watchCache struct {
	slots      [2][]byte
	hash       [2][32]byte
	generation [2]int
	active     int
}

func (w *watchCache) restart() {
	w.active = 0
	newest := 0
	for k, slot := range w.slots {
		if len(slot) == pet.Size && sha256.Sum256(slot) == w.hash[k] && w.generation[k] > newest {
			w.active = k
			newest = w.generation[k]
		}
	}
}

func (w *watchCache) poll(t *testing.T, b *bridge, interrupt bool) bool {
	t.Helper()
	saved := w.slots[w.active]
	c, s := net.Pipe()
	go b.servePet(s)
	defer c.Close()
	c.SetDeadline(time.Now().Add(3 * time.Second))
	command := []byte{'G'}
	previous := sha256.Sum256(saved)
	if saved != nil {
		command = append([]byte{'M'}, previous[:]...)
	}
	if _, err := c.Write(command); err != nil {
		t.Fatal(err)
	}
	packet, err := io.ReadAll(c)
	if err != nil || len(packet) != 32+pet.Size {
		t.Fatal("no verified face")
	}
	digest := sha256.Sum256(packet[32:])
	if !bytes.Equal(packet[:32], digest[:]) {
		t.Fatal("bad transfer")
	}
	if previous == digest {
		return false
	}
	next := 1 - w.active
	if interrupt {
		w.slots[next] = bytes.Clone(packet[32:256])
		return false
	}
	w.slots[next] = packet[32:]
	w.hash[next] = digest
	w.generation[next] = w.generation[w.active] + 1
	w.active = next
	return true
}

func syntheticPet(t *testing.T) []byte {
	t.Helper()
	sheet := image.NewNRGBA(image.Rect(0, 0, 1536, 1872))
	sheet.SetNRGBA(0, 0, color.NRGBA{B: 255, A: 255})
	var buf bytes.Buffer
	if png.Encode(&buf, sheet) != nil {
		t.Fatal("fixture")
	}
	return buf.Bytes()
}

func TestRefreshPet(t *testing.T) {
	f := fake(t)
	f.subscribe()
	var session checkSession
	var last string
	advance := func(want string) {
		t.Helper()
		if session.advance(&f.bridge, func(stage string) { last = stage }) != nil || last != want {
			t.Fatal("stage", last, want)
		}
	}
	advance("waiting")
	if f.refreshPet() == nil {
		t.Fatal("refresh before connection")
	}
	if _, err := f.confirm(reply{RequestID: f.requestID, Result: "standard", Messages: true}); err != nil {
		t.Fatal("connect")
	}
	advance("confirmed")
	voice := f.chat.session
	var w watchCache
	if !w.poll(t, &f.bridge, false) || !bytes.Equal(w.slots[w.active], pet.Standard()) {
		t.Fatal("initial standard")
	}
	q, err := f.ask(voice, "Test question")
	if err != nil {
		t.Fatal("question")
	}
	start := func() {
		t.Helper()
		before := f.events
		if f.refreshPet() != nil || !f.withPet || f.events != before+1 || f.refreshPet() == nil {
			t.Fatal("duplicate check")
		}
		session.refresh = "fetchPet"
	}
	f.sheet = syntheticPet(t)
	start()
	stale := f.requestID
	f.answer(stale, "pet", true, true)
	advance("petWaiting")
	if f.chat.session != voice || f.respond(answer{ID: q.id, Text: "OK"}) != nil || <-q.result != "OK" {
		t.Fatal("voice interrupted")
	}
	before := f.events
	f.nowAt = f.nowAt.Add(time.Hour)
	advance("petWaiting")
	if f.events != before || w.poll(t, &f.bridge, true) {
		t.Fatal("timer or partial write")
	}
	advance("petWaiting")
	w.restart()
	if !bytes.Equal(w.slots[w.active], pet.Standard()) || !w.poll(t, &f.bridge, false) {
		t.Fatal("reconnect")
	}
	advance("petWaiting")
	if w.poll(t, &f.bridge, false) {
		t.Fatal("wrote twice")
	}
	advance("petDone")
	w.restart()
	previous := bytes.Clone(w.slots[w.active])
	if !bytes.Equal(previous, f.atlas) {
		t.Fatal("lost committed face")
	}
	start()
	f.answer(stale, "standard", false, false)
	f.answer(f.requestID, "pet", true, true)
	advance("petWaiting")
	if w.poll(t, &f.bridge, false) {
		t.Fatal("unchanged write")
	}
	advance("petSame")
	for _, failure := range []string{"unavailable", "mismatch", "invalid", "expired"} {
		start()
		switch failure {
		case "unavailable":
			f.answer(f.requestID, "unavailable", false, true)
		case "mismatch":
			if _, err := f.confirm(reply{RequestID: f.requestID, Result: "pet", ProfilePetID: "first", SheetPetID: "other"}); err == nil {
				t.Fatal("foreign")
			}
		case "invalid":
			f.sheet = []byte("bad")
			f.answer(f.requestID, "pet", true, false)
		case "expired":
			f.nowAt = f.nowAt.Add(6 * time.Minute)
			f.answer(f.requestID, "standard", false, false)
		}
		advance("petFailed")
		if w.poll(t, &f.bridge, false) || !bytes.Equal(f.atlas, previous) || f.chat.session != voice {
			t.Fatal(failure)
		}
	}
	start()
	f.answer(f.requestID, "standard", false, true)
	if !w.poll(t, &f.bridge, false) || !bytes.Equal(w.slots[w.active], pet.Standard()) {
		t.Fatal("standard not restored")
	}
	advance("petWaiting")
	if w.poll(t, &f.bridge, false) {
		t.Fatal("standard rewrite")
	}
	advance("petDone")
	start()
	request := f.requestID
	raw, err := os.ReadFile(filepath.Join(f.dir, "subscription.json"))
	if err != nil || bytes.Contains(raw, []byte(request)) || bytes.Contains(raw, []byte("synthetic-profile")) || len(raw) > 4096 {
		t.Fatal("private data persisted")
	}
	f.expect("disconnect", "unsubscribed")
	f.answer(request, "standard", false, false)
	other := fake(t)
	other.subscribe()
	other.answer(request, "standard", false, false)
	if len(other.atlas) != 0 || len(f.atlas) != 0 || f.refresh != nil || other.refreshPet() == nil {
		t.Fatal("cross session")
	}
}

func TestPetCheckAfterForegroundAnswer(t *testing.T) {
	f := inboxFixture(t)
	var w watchCache
	if !w.poll(t, &f.bridge, false) {
		t.Fatal("initial face")
	}
	f.sheet = syntheticPet(t)
	turn := func(advance time.Duration, want bool) string {
		t.Helper()
		f.nowAt = f.nowAt.Add(advance)
		before := f.events
		q, err := f.ask(f.chat.session, "Test question")
		if err != nil {
			t.Fatal(err)
		}
		res := f.call("tools/call", object{"name": answerTool, "arguments": object{"request_id": q.id, "answer": "OK"}})["result"].(object)
		text := res["content"].([]any)[0].(object)["text"].(string)
		if res["isError"] != false || len(q.result) != 1 || <-q.result != "OK" || f.events != before+1 || f.withPet {
			t.Fatal("interrupted or added an event")
		}
		if want {
			p := f.chat.autoPet
			if p == nil || q.id == p.id || !strings.Contains(text, "request_id "+p.id) {
				t.Fatal("missing distinct check")
			}
			return p.id
		}
		if strings.Contains(text, "request_id") {
			t.Fatal("unexpected check")
		}
		return ""
	}
	turn(29*time.Minute, false)
	id := turn(time.Minute, true)
	turn(0, false)
	f.answer("foreign", "standard", false, false)
	f.answer(id, "pet", true, true)
	f.answer(id, "standard", false, false)
	if !w.poll(t, &f.bridge, false) || bytes.Equal(f.atlas, pet.Standard()) {
		t.Fatal("automatic change missing")
	}
	last := bytes.Clone(f.atlas)
	turn(time.Minute, false)
	f.answer(turn(petCheckInterval, true), "pet", true, true)
	if w.poll(t, &f.bridge, false) {
		t.Fatal("identical face rewritten")
	}
	f.answer(turn(petCheckInterval, true), "unavailable", false, true)
	id = turn(petCheckInterval, true)
	f.nowAt = f.nowAt.Add(5 * time.Minute)
	f.answer(id, "standard", false, false)
	f.sheet = []byte("invalid image")
	f.answer(turn(petCheckInterval, true), "pet", true, true)
	if w.poll(t, &f.bridge, false) || !bytes.Equal(last, f.atlas) {
		t.Fatal("failed check changed face")
	}
	f.answer(turn(petCheckInterval, true), "standard", false, true)
	if !w.poll(t, &f.bridge, false) || !bytes.Equal(f.atlas, pet.Standard()) {
		t.Fatal("standard face missing")
	}
	id = turn(petCheckInterval, true)
	f.expect("check-pet", "awaiting_reply")
	if _, err := f.confirm(reply{RequestID: f.requestID, Result: "standard", Messages: true}); err != nil {
		t.Fatal(err)
	}
	f.answer(id, "standard", false, false)
	turn(0, false)
	if f.refreshPet() != nil {
		t.Fatal("manual update blocked")
	}
	f.answer(f.requestID, "standard", false, true)
	// Even after the interval, do not displace a manual update awaiting
	// a fresh watch digest. The next turn after that is eligible again.
	turn(petCheckInterval, false)
	if w.poll(t, &f.bridge, false) || f.refreshState() != "petSame" {
		t.Fatal("manual status changed")
	}
	turn(0, true)
}

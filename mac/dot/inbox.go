package main

import (
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"io"
	"net"
	"regexp"
	"strings"
	"time"
	"unicode/utf8"
)

const sendTool = "send_message_to_charm"
const inboxTTL = 30 * time.Minute
const maxPending = 32
const maxReceipts = 256
const inboxWait = 25 * time.Second

var messageID = regexp.MustCompile("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$")

func sendCatalog() object {
	return object{"name": sendTool,
		"description": "Send a permitted follow-up or an independent message to the paired watch. Lead with the result and use short lines for the round display. For a follow-up within 30 minutes of reply_to_charm include that question's request_id. For an independent message use connection_id from the current successful check. If missing after a restart, use request_charm_connection once and wait for confirmation before sending. Never replace a rejected answer with a new message. Respect sharing permissions and the intended destination. No commands, credentials or duplicate notifications. Generate a fresh lowercase UUID message_id per message. Retry only with identical fields. Acceptance means queued on the " + mcpHost() + ". Only for a requested follow-up with request_id, you may attach one private PNG, JPEG or WebP as image. Include a useful caption in text. Never send a file link.",
		"_meta":       object{"openai/fileParams": []string{"image"}},
		"inputSchema": schema(object{
			"image":         fileSchema(),
			"message_id":    object{"type": "string", "format": "uuid"},
			"request_id":    object{"type": "string", "minLength": 1},
			"connection_id": object{"type": "string", "minLength": 1},
			"text":          object{"type": "string", "minLength": 1, "maxLength": 4096},
		}, "message_id", "text"),
		"annotations": object{"readOnlyHint": false, "destructiveHint": false, "openWorldHint": true, "idempotentHint": true}}
}

type outbound struct {
	ID         string          `json:"message_id"`
	Text       string          `json:"text"`
	Request    string          `json:"request_id,omitempty"`
	Connection string          `json:"connection_id,omitempty"`
	Image      json.RawMessage `json:"image,omitempty"`
}

// A retry can renew the signed URL or rename the same attachment. Keep
// only its stable identity in the receipt, leaving the original for attach.
func (m outbound) receiptDigest() [32]byte {
	if m.Image != nil {
		var file struct {
			ID string `json:"file_id"`
		}
		if json.Unmarshal(m.Image, &file) == nil && file.ID != "" {
			m.Image, _ = json.Marshal(file)
		}
	}
	raw, _ := json.Marshal(m)
	return sha256.Sum256(raw)
}

// Check field presence as well as values. A blank or null request_id
// must never downgrade a follow-up to an independent message.
func decodeMessage(raw json.RawMessage) (outbound, bool) {
	var args object
	if json.Unmarshal(raw, &args) != nil {
		return outbound{}, false
	}
	var m outbound
	if image, ok := args["image"]; ok {
		m.Image, _ = json.Marshal(image)
		delete(args, "image")
	}
	m.ID, _ = args["message_id"].(string)
	m.Text, _ = args["text"].(string)
	m.Request, _ = args["request_id"].(string)
	m.Connection, _ = args["connection_id"].(string)
	return m, len(args) == 3 && m.ID != "" && m.Text != "" && (m.Request != "") != (m.Connection != "")
}

type origin struct {
	awaitingFirst bool
	text          string
	until         time.Time
}
type delivery struct {
	token string
	body  string
	until time.Time
}
type receipt struct {
	digest [32]byte
	until  time.Time
}

// All access goes through bridge.update. Nothing here enters subscription.json.
type inbox struct {
	connection string
	watch      [32]byte
	origins    map[string]origin
	queue      []delivery
	seen       map[string]receipt
	changed    chan struct{}
	pictures   map[string]*picture
}

func (i *inbox) wake() {
	if i.changed != nil {
		close(i.changed)
		i.changed = nil
	}
}

func (i *inbox) prune(now time.Time) {
	for id, p := range i.pictures {
		if !now.Before(p.until) {
			p.cancel()
			delete(i.pictures, id)
		}
	}
	for id, o := range i.origins {
		if !now.Before(o.until) {
			delete(i.origins, id)
		}
	}
	for id, r := range i.seen {
		if !now.Before(r.until) {
			delete(i.seen, id)
		}
	}
	for len(i.queue) > 0 && !now.Before(i.queue[0].until) {
		i.pop()
	}
}

func (i *inbox) pop() {
	i.queue[0] = delivery{}
	i.queue = i.queue[1:]
}

func (i *inbox) remember(q *question, now time.Time, awaitingFirst bool) bool {
	if i.origins == nil {
		i.origins = make(map[string]origin)
	}
	if len(i.origins) >= maxReceipts {
		var oldest string
		for id, o := range i.origins {
			if o.awaitingFirst {
				continue
			}
			if oldest == "" || o.until.Before(i.origins[oldest].until) {
				oldest = id
			}
		}
		if oldest == "" {
			return false
		}
		delete(i.origins, oldest)
	}
	i.origins[q.id] = origin{awaitingFirst: awaitingFirst, text: q.text, until: now.Add(inboxTTL)}
	return true
}

func (b *bridge) send(m outbound) error {
	if (m.Image != nil && m.Request == "") || !messageID.MatchString(m.ID) || (m.Request == "") == (m.Connection == "") ||
		!utf8.ValidString(m.Text) || strings.TrimSpace(m.Text) == "" || strings.IndexByte(m.Text, 0) >= 0 ||
		utf8.RuneCountInString(m.Text) > 4096 {
		return rejected
	}
	sum := m.receiptDigest()
	return b.update(func(s *state) error {
		i := &b.chat.inbox
		if b.chat.session == "" || i.watch == [32]byte{} {
			return rejected
		}
		if prior, ok := i.seen[m.ID]; ok {
			if prior.digest != sum {
				return rejected
			}
			return nil
		}
		if len(i.queue) >= maxPending || len(i.seen) >= maxReceipts {
			return rejected
		}
		var question string
		if m.Request != "" {
			o, ok := i.origins[m.Request]
			if !ok || o.awaitingFirst {
				return rejected
			}
			question = o.text
		} else if m.Connection != i.connection {
			return rejected
		}
		if i.seen == nil {
			i.seen = make(map[string]receipt)
		}
		until := b.now().Add(inboxTTL)
		i.enqueue(m.Request, question, m.Text, until, b.attach(m.Image))
		i.seen[m.ID] = receipt{sum, until}
		return nil
	})
}

// The bridge lock covers admission, token creation and the state transition.
func (i *inbox) enqueue(request, question, text string, until time.Time, prefix string) {
	var parent [16]byte
	if request != "" {
		tag := sha256.Sum256([]byte(request))
		copy(parent[:], tag[:16])
	}
	// A new admission must never match a stale ACK.
	key := sha256.Sum256([]byte(randomID()))
	token := hex.EncodeToString(key[:16])
	i.queue = append(i.queue, delivery{token, prefix + token + hex.EncodeToString(parent[:]) + question + "\x00" + text, until})
	i.wake()
}

// The private relay supplies the verified watch certificate fingerprint.
// A new pairing requires a new confirmation. Never move pending text between watches.
func (b *bridge) collect(watch [32]byte, ack string, wait time.Duration) (string, error) {
	var body, session string
	var changed chan struct{}
	read := func(s *state) error {
		i := &b.chat.inbox
		if watch == [32]byte{} || b.chat.session == "" || (session != "" && session != b.chat.session) ||
			(i.watch != [32]byte{} && watch != i.watch) {
			return rejected
		}
		if ack != "" {
			if i.watch == watch && len(i.queue) > 0 && i.queue[0].token == ack {
				i.pop()
			}
			return nil
		}
		session = b.chat.session
		i.watch = watch
		if len(i.queue) > 0 {
			body = i.queue[0].body
			return nil
		}
		if i.changed == nil {
			i.changed = make(chan struct{})
		}
		changed = i.changed
		return nil
	}
	if err := b.update(read); err != nil {
		return "", err
	}
	if changed != nil && wait > 0 {
		select {
		case <-changed:
			if err := b.update(read); err != nil {
				return "", err
			}
		case <-time.After(wait):
		}
	}
	return body, nil
}

func (b *bridge) serveInbox(c net.Conn, acknowledge bool) {
	var watch [32]byte
	if _, err := io.ReadFull(c, watch[:]); err != nil {
		return
	}
	var ack string
	if acknowledge {
		var id [32]byte
		if _, err := io.ReadFull(c, id[:]); err != nil {
			return
		}
		ack = string(id[:])
	}
	body, err := b.collect(watch, ack, inboxWait)
	if err != nil {
		return
	}
	c.SetWriteDeadline(time.Now().Add(3 * time.Second))
	// A partial local write cannot become a shorter, acknowledged message.
	var length [4]byte
	binary.BigEndian.PutUint32(length[:], uint32(len(body)))
	if _, err := c.Write(length[:]); err == nil {
		io.WriteString(c, body)
	}
}

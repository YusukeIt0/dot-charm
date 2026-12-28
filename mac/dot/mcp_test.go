package main

import (
	"bytes"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"image"
	"image/color"
	"image/png"
	"io"
	"net/http"
	"net/netip"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/dot/internal/pet"
)

type roundTrip func(*http.Request) (*http.Response, error)

func (f roundTrip) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }

type receiver struct {
	bridge
	t                                      *testing.T
	nowAt                                  time.Time
	key                                    []byte
	badEcho                                bool
	code, verifications, events, downloads int
	requestID                              string
	voice                                  string
	sheet                                  []byte
	dual, withPet                          bool
}

func fake(t *testing.T) *receiver {
	f := &receiver{t: t, nowAt: time.Unix(1800000000, 0), key: bytes.Repeat([]byte{8}, 32), code: 200}
	f.bridge = bridge{dir: filepath.Join(t.TempDir(), "Dot"), now: func() time.Time { return f.nowAt }, http: client()}
	f.http.Transport = roundTrip(f.receive)
	return f
}

func (f *receiver) receive(r *http.Request) (*http.Response, error) {
	reply := func(status int, data []byte) (*http.Response, error) {
		return &http.Response{StatusCode: status, Header: make(http.Header), Body: io.NopCloser(bytes.NewReader(data))}, nil
	}
	if r.Method == "GET" {
		f.downloads++
		if r.Header.Get("webhook-signature") != "" {
			f.t.Fatal("signature on sheet request")
		}
		return reply(200, f.sheet)
	}
	body, _ := io.ReadAll(r.Body)
	id := r.Header.Get("webhook-id")
	key := hmac.New(sha256.New, f.key)
	io.WriteString(key, id+"."+r.Header.Get("webhook-timestamp")+".")
	key.Write(body)
	signatures := strings.Fields(r.Header.Get("webhook-signature"))
	if len(signatures) == 0 || signatures[0] != "v1,"+base64.StdEncoding.EncodeToString(key.Sum(nil)) ||
		r.Header.Get("X-MCP-Subscription-Id") == "" {
		f.t.Fatal("unsigned event")
	}
	f.dual = len(signatures) == 2
	var v struct {
		Type, Challenge, Name, EventID string
		Data                           map[string]any
	}
	if json.Unmarshal(body, &v) != nil {
		f.t.Fatal("invalid body")
	}
	if v.Type == "verification" {
		f.verifications++
		if f.badEcho {
			v.Challenge = "wrong"
		}
		echo, _ := json.Marshal(object{"challenge": v.Challenge})
		return reply(200, echo)
	}
	f.events++
	voice := f.voice
	if voice == "" {
		voice = "Test question"
	}
	if v.Name != eventName || v.EventID != id || (len(v.Data) != 2 && (len(v.Data) != 3 || v.Data["message"] != voice)) || v.Data["include_pet"] == nil {
		f.t.Fatal("wrong event")
	}
	f.withPet, _ = v.Data["include_pet"].(bool)
	f.requestID, _ = v.Data["request_id"].(string)
	if f.requestID == "" {
		f.t.Fatal("missing challenge")
	}
	return reply(f.code, nil)
}

// Exercise the same framing as the embedded transport on every request.
func (f *receiver) call(method string, params object) object {
	f.t.Helper()
	input, _ := json.Marshal(object{"jsonrpc": "2.0", "id": 42, "method": method, "params": params})
	var out bytes.Buffer
	if f.serve(bytes.NewReader(input), &out) != nil {
		f.t.Fatal("stdio")
	}
	if strings.Contains(out.String(), "whsec_") || strings.Contains(out.String(), "private-sample") {
		f.t.Fatal("leaked private data")
	}
	var v object
	if json.Unmarshal(out.Bytes(), &v) != nil || v["id"] != float64(42) {
		f.t.Fatal("invalid response")
	}
	return v
}
func (f *receiver) respond(a answer) error {
	_, err := f.bridge.respond(a)
	return err
}

func (f *receiver) registration() object {
	return object{"name": eventName, "arguments": object{}, "delivery": object{"mode": "webhook",
		"url": "https://chatgpt.com/private-sample", "secret": "whsec_" + base64.StdEncoding.EncodeToString(f.key)}}
}
func (f *receiver) subscribe() string {
	f.t.Helper()
	res, ok := f.call("events/subscribe", f.registration())["result"].(map[string]any)
	if !ok || res["refreshBefore"] == nil {
		f.t.Fatal("subscription failed")
	}
	return res["id"].(string)
}
func (f *receiver) expect(action, want string) {
	f.t.Helper()
	v, e := f.local(action)
	if e != nil || v != want {
		f.t.Fatalf("%s: got %q %v, want %q", action, v, e, want)
	}
}
func (f *receiver) answer(id, result string, attach, success bool) {
	f.t.Helper()
	args := object{"request_id": id, "result": result}
	if attach {
		args["profile_pet_id"], args["sheet_pet_id"] = "synthetic-profile", "synthetic-profile"
		args["sheet"] = object{"file_id": "file_test", "download_url": "https://files.oaiusercontent.com/private-sample"}
	}
	res := f.call("tools/call", object{"name": confirmTool, "arguments": args})["result"].(map[string]any)
	if res["isError"] != !success {
		f.t.Fatal("unexpected acceptance state")
	}
}

func TestMCPHostMessages(t *testing.T) {
	host := map[string]string{"darwin": "Mac", "linux": "Linux computer"}[runtime.GOOS]
	f := inboxFixture(t)
	if _, err := f.collect(firstWatch, "", 0); err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(sendCatalog()["description"].(string), "Acceptance means queued on the "+host+".") {
		t.Fatal("wrong host in message tool description")
	}
	call := func(name string, args object) string {
		t.Helper()
		res := f.call("tools/call", object{"name": name, "arguments": args})["result"].(object)
		if res["isError"] != false {
			t.Fatal("unexpected tool error", name)
		}
		return res["content"].([]any)[0].(object)["text"].(string)
	}

	f.nowAt = f.nowAt.Add(petCheckInterval)
	q, err := f.ask(f.chat.session, "Test question")
	if err != nil {
		t.Fatal(err)
	}
	reply := call(answerTool, object{"request_id": q.id, "answer": "OK"})
	if !strings.HasPrefix(reply, "Answer accepted by the "+host+". Optional separate Pet check") || f.chat.autoPet == nil {
		t.Fatal("wrong answer receipt")
	}
	if call(confirmTool, object{"request_id": f.chat.autoPet.id, "result": "unavailable"}) != "Pet check received. The "+host+" will verify it separately. No message is needed." {
		t.Fatal("wrong Pet receipt")
	}
	if call(recheckTool, object{}) != "Check queued on the "+host+". Wait for the subscribed conversation to confirm it. No message was sent to the watch." {
		t.Fatal("wrong connection check receipt")
	}
	if !strings.HasPrefix(call(confirmTool, proof(f.requestID)), "Reply received by the "+host+". Use connection_id ") {
		t.Fatal("wrong confirmation receipt")
	}
	msg := object{"connection_id": f.chat.inbox.connection, "message_id": message(1), "text": "Hello"}
	if call(sendTool, msg) != "Accepted by the "+host+". Watch storage and display are unconfirmed." {
		t.Fatal("wrong send receipt")
	}
}

func TestRoundTrip(t *testing.T) {
	f := fake(t)
	for _, method := range []string{"initialize", "events/list", "tools/list", "ping"} {
		if f.call(method, object{})["result"] == nil {
			t.Fatal(method)
		}
	}
	f.expect("status", "unsubscribed")
	f.badEcho = true
	if f.call("events/subscribe", f.registration())["error"].(map[string]any)["code"] != float64(-32015) {
		t.Fatal("wrong error")
	}
	f.expect("check", "unsubscribed")
	f.badEcho = false
	id := f.subscribe()
	if f.subscribe() != id || f.verifications != 2 {
		t.Fatal("refresh")
	}
	other := f.registration()
	other["delivery"].(object)["url"] = "https://chatgpt.com/other"
	if f.call("events/subscribe", other)["error"] == nil {
		t.Fatal("replaced owner")
	}
	f.call("events/unsubscribe", other)
	f.expect("status", "subscribed")
	f.expect("check", "awaiting_reply")
	f.answer(f.requestID, "pet", true, false)
	f.answer("different", "ok", false, false)
	f.answer(f.requestID, "ok", false, true)
	f.answer(f.requestID, "ok", false, false)
	f.expect("status", "replied_ok")
	f.expect("check-pet", "awaiting_reply")
	stale := f.requestID
	f.nowAt = f.nowAt.Add(5 * time.Minute)
	f.answer(stale, "pet", true, false)
	if f.downloads != 0 {
		t.Fatal("unexpected download")
	}
	f.expect("status", "subscribed")
	f.expect("check-pet", "awaiting_reply")
	f.answer(stale, "standard", false, false)
	f.answer(f.requestID, "standard", false, true)
	f.expect("status", "replied_standard")
	f.expect("check-pet", "awaiting_reply")
	f.answer(f.requestID, "unavailable", false, true)
	f.expect("status", "replied_unavailable")
	for range 2 {
		f.call("events/unsubscribe", f.registration())
		f.expect("status", "unsubscribed")
	}
	if files, _ := os.ReadDir(f.dir); len(files) != 0 {
		t.Fatal("state retained")
	}
}

func TestReceivePet(t *testing.T) {
	f := fake(t)
	var session checkSession
	var stages []string
	advance := func() {
		t.Helper()
		if session.advance(&f.bridge, func(s string) { stages = append(stages, s) }) != nil {
			t.Fatal("connection")
		}
	}
	advance()
	f.subscribe()
	advance()
	if !f.withPet || f.events != 1 {
		t.Fatal("first request did not ask for the Pet")
	}
	f.answer(f.requestID, "pet", false, false)
	for _, pair := range [][2]string{{"", ""}, {"matching", ""}, {"", "matching"}, {"profile", "other"}} {
		args := object{"request_id": f.requestID, "result": "pet", "profile_pet_id": pair[0], "sheet_pet_id": pair[1],
			"sheet": object{"file_id": "file_test", "download_url": "https://files.oaiusercontent.com/private-sample"}}
		resp := f.call("tools/call", object{"name": confirmTool, "arguments": args})["result"].(object)
		if resp["isError"] != true || f.downloads != 0 {
			t.Fatal("unmatched Pet")
		}
	}
	f.sheet = []byte("bad")
	f.answer(f.requestID, "pet", true, false)
	f.expect("status", "awaiting_reply")
	sheet := image.NewNRGBA(image.Rect(0, 0, 1536, 2288))
	sheet.SetNRGBA(0, 0, color.NRGBA{R: 255, A: 255})
	var buf bytes.Buffer
	if png.Encode(&buf, sheet) != nil {
		t.Fatal("fixture")
	}
	f.sheet = buf.Bytes()
	f.answer(f.requestID, "pet", true, true)
	f.expect("status", "replied_pet")
	advance()
	f.answer(f.requestID, "pet", true, false)
	if strings.Join(stages, ",") != "setup,waiting,enableVoice" || f.events != 1 || f.downloads != 2 {
		t.Fatal("unexpected confirmation or repeated transfer")
	}
	file := filepath.Join(f.dir, "subscription.json")
	fi, e := os.Stat(file)
	if e != nil || fi.Mode().Perm() != 0600 {
		t.Fatal("permissions")
	}
	raw, _ := os.ReadFile(file)
	if len(raw) > 4096 || bytes.Contains(raw, []byte("synthetic-profile")) || bytes.Contains(raw, []byte("oaiusercontent")) || bytes.Contains(raw, []byte("file_test")) {
		t.Fatal("retained download reference")
	}
	f.nowAt = f.nowAt.Add(6 * time.Minute)
	advance()
	if f.events != 1 {
		t.Fatal("repeated Pet request")
	}
	f.expect("status", "subscribed")
	if f.update(func(s *state) error {
		if len(s.Atlas) != pet.Size || s.Atlas[1] != 0xf8 {
			t.Fatal("lost waiting Pet")
		}
		return nil
	}) != nil {
		t.Fatal("no record")
	}
	f.expect("disconnect", "unsubscribed")
	if f.atlas != nil {
		t.Fatal("artwork after disconnect")
	}
	f.answer(f.requestID, "pet", true, false)
	if f.downloads != 2 {
		t.Fatal("replay")
	}
}

func TestValidationAndRotation(t *testing.T) {
	f := fake(t)
	invalid := f.registration()
	invalid["delivery"].(object)["secret"] = "whsec_dGVzdA=="
	if f.call("events/subscribe", invalid)["error"] == nil || f.verifications != 0 {
		t.Fatal("short secret")
	}
	id := f.subscribe()
	f.key = bytes.Repeat([]byte{9}, 32)
	if f.subscribe() != id || !f.dual || f.verifications != 2 {
		t.Fatal("rotation")
	}
	f.nowAt = f.nowAt.Add(2 * time.Minute)
	f.code = 410
	if _, e := f.local("check"); e == nil || f.events != 1 || f.dual {
		t.Fatal("expired signature or retry")
	}
	f.expect("status", "unsubscribed")
	reg := f.registration()
	reg["ttlMs"] = 1000
	f.call("events/subscribe", reg)
	f.nowAt = f.nowAt.Add(time.Second)
	f.expect("status", "unsubscribed")
}

func TestNoLocalTargets(t *testing.T) {
	for _, address := range []string{"::", "127.0.0.1", "169.254.0.1", "0.1.2.3", "::ffff:192.168.0.1", "100.64.1.2", "::1", "fc00::1", "2001:db8::1", "64:ff9b::7f00:1", "203.0.113.1", "224.0.0.1"} {
		if public(netip.MustParseAddr(address)) {
			t.Fatal(address)
		}
	}
	if !public(netip.MustParseAddr("1.1.1.1")) || !public(netip.MustParseAddr("2606:4700:4700::1111")) {
		t.Fatal("public IP rejected")
	}
	for _, raw := range []string{"https://chatgpt.com@host/s", "http://chatgpt.com/s", "https://chatgpt.com.example/s", "https://chatgpt.com:8080/s", "https://evilopenai.com/s", "https://127.0.0.1/s", "file:///tmp", "https://a.oaiusercontent.com/s#bad"} {
		if destination(raw, true) || destination(raw, false) {
			t.Fatal(raw)
		}
	}
	if destination("https://chatgpt.com/s", true) || destination("https://file.oaiusercontent.com/s", false) {
		t.Fatal("cross-purpose host")
	}
}

func TestNoPetStillConnects(t *testing.T) {
	for _, result := range []string{"ok", "standard", "unavailable"} {
		t.Run(result, func(t *testing.T) {
			f := fake(t)
			f.subscribe()
			var s checkSession
			var stage string
			report := func(next string) { stage = next }
			if s.advance(&f.bridge, report) != nil || !f.withPet || stage != "waiting" {
				t.Fatal("first check")
			}
			f.answer(f.requestID, result, true, false)
			f.answer(f.requestID, result, false, true)
			if s.advance(&f.bridge, report) != nil || stage != "enableVoice" || f.events != 1 || f.downloads != 0 || (result == "standard") != (len(f.atlas) == pet.Size) {
				t.Fatal("missing fallback")
			}
		})
	}
}

func TestSheetFileParameter(t *testing.T) {
	f := fake(t)
	catalog := f.call("tools/list", object{})["result"].(object)["tools"].([]any)[0].(object)
	fields := catalog["_meta"].(object)["openai/fileParams"].([]any)
	schema := catalog["inputSchema"].(object)
	if len(fields) != 1 || fields[0] != "sheet" || len(schema["required"].([]any)) != 2 {
		t.Fatal("expected one optional file")
	}
	sheet := schema["properties"].(object)["sheet"].(object)
	props := sheet["properties"].(object)
	for _, key := range []string{"file_id", "download_url", "mime_type", "file_name"} {
		if props[key].(object)["type"] != "string" {
			t.Fatal(key)
		}
	}
	required := sheet["required"].([]any)
	if len(required) != 2 || required[0] != "download_url" || required[1] != "file_id" {
		t.Fatal("file contract")
	}
}

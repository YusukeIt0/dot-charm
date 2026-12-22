package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"image"
	"image/color"
	"image/jpeg"
	"image/png"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"testing/synctest"
	"time"
)

func fileInput() object {
	return object{"download_url": "https://files.oaiusercontent.com/private-sample?sig=test", "file_id": "file_sample"}
}

func (f *receiver) picture(key string) []byte {
	f.t.Helper()
	c, peer := net.Pipe()
	defer c.Close()
	go f.servePet(peer)
	c.SetDeadline(time.Now().Add(time.Second))
	if _, err := io.WriteString(c, "P"+key); err != nil {
		f.t.Fatal(err)
	}
	data, err := io.ReadAll(c)
	if err != nil || len(data) == 0 {
		f.t.Fatal("missing image response")
	}
	return data
}

func TestPictureDelivery(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		f := inboxFixture(t)
		connection := f.requestID
		for _, item := range f.call("tools/list", object{})["result"].(object)["tools"].([]any)[1:3] {
			tool := item.(object)
			fields := tool["_meta"].(object)["openai/fileParams"].([]any)
			s := tool["inputSchema"].(object)
			if len(fields) != 1 || fields[0] != "image" || len(s["required"].([]any)) != 2 || s["properties"].(object)["image"] == nil {
				t.Fatal("missing optional image")
			}
		}
		f.collect(firstWatch, "", 0)
		q, err := f.ask(f.chat.session, "Test question")
		if err != nil {
			t.Fatal(err)
		}
		var buf bytes.Buffer
		src := image.NewNRGBA(image.Rect(0, 0, 640, 320))
		for x := 0; x < 12; x++ {
			for y := 0; y < 12; y++ {
				src.SetNRGBA(x, y, color.NRGBA{R: 255, A: 255})
			}
		}
		if err := png.Encode(&buf, src); err != nil {
			t.Fatal(err)
		}
		f.sheet = buf.Bytes()
		unblock := make(chan struct{})
		f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
			<-unblock
			return f.receive(r)
		})
		call := func(tool string, args object, accept bool) {
			t.Helper()
			response := f.call("tools/call", object{"name": tool, "arguments": args})["result"].(object)
			if response["isError"] == accept {
				t.Fatal("wrong admission")
			}
		}
		call(answerTool, object{"request_id": "stale", "answer": "wrong", "image": fileInput()}, false)
		first := object{"request_id": q.id, "answer": "caption", "image": fileInput()}
		call(answerTool, first, true)
		call(answerTool, first, false)
		result := <-q.result
		if len(result) != 33+len("caption") || result[0] != 0 || result[33:] != "caption" || f.picture(result[1:33])[0] != 1 {
			t.Fatal("caption blocked by pending transfer")
		}
		close(unblock)
		synctest.Wait()
		got := f.picture(result[1:33])
		if len(got) != 5+2*320*160 || got[0] != 2 || binary.BigEndian.Uint16(got[1:]) != 320 || binary.BigEndian.Uint16(got[3:]) != 160 ||
			binary.LittleEndian.Uint16(got[5:]) != 0xf800 || binary.LittleEndian.Uint16(got[len(got)-2:]) != 0 {
			t.Fatal("wrong frame")
		}
		// Fill the rest of the cache with newer frames. The next image
		// replaces the oldest without affecting the follow-up association.
		f.nowAt = f.nowAt.Add(time.Second)
		for n := range maxPending - 1 {
			f.chat.inbox.pictures[message(n)] = &picture{until: f.nowAt.Add(inboxTTL), cancel: func() {}, frame: got}
		}
		if f.picture(result[1:33])[0] != 2 {
			t.Fatal("early eviction")
		}
		next := object{"request_id": q.id, "message_id": message(1), "text": "next", "image": fileInput()}
		call(sendTool, next, true)
		call(sendTool, next, true)
		next["image"].(object)["download_url"] = "https://files.oaiusercontent.com/private-sample?sig=renewed"
		call(sendTool, next, true)
		next["image"].(object)["file_name"] = "renamed.png"
		call(sendTool, next, true)
		next["image"].(object)["file_id"] = "changed"
		call(sendTool, next, false)
		delete(next, "image")
		call(sendTool, next, false)
		call(sendTool, object{"connection_id": connection, "message_id": message(2), "text": "independent", "image": fileInput()}, false)
		synctest.Wait()
		if len(f.chat.inbox.pictures) != maxPending || f.picture(result[1:33])[0] != 0 {
			t.Fatal("cache limit or oldest eviction")
		}
		body, err := f.collect(firstWatch, "", 0)
		if err != nil || len(body) < 99 || body[0] != 0 || body[1:33] == result[1:33] || !strings.HasSuffix(body, "Test question\x00next") || !bytes.Equal(f.picture(body[1:33]), got) || f.downloads != 2 {
			t.Fatal("missing or repeated follow-up")
		}
		f.collect(firstWatch, body[33:65], 0)
		if replay, _ := f.collect(firstWatch, "", 0); replay != "" || f.picture(body[1:33])[0] != 2 {
			t.Fatal("ack must remove just the message")
		}
		raw, err := os.ReadFile(filepath.Join(f.dir, "subscription.json"))
		if err != nil || bytes.Contains(raw, []byte("file_sample")) || bytes.Contains(raw, []byte("oaiusercontent")) || bytes.Contains(raw, []byte(result[1:33])) {
			t.Fatal("private attachment persisted")
		}
		f.nowAt = f.nowAt.Add(inboxTTL)
		if f.picture(body[1:33])[0] != 0 || len(f.chat.inbox.pictures) != 0 {
			t.Fatal("expired image served")
		}
	})
}

func TestPictureFailuresKeepText(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		f := inboxFixture(t)
		f.collect(firstWatch, "", 0)
		for _, raw := range []string{"http://files.oaiusercontent.com/x?sig=a", "https://example.com/x?sig=a", "https://cdn.openai.com/x?sig=a", "https://files.oaiusercontent.com/x"} {
			q, _ := f.ask(f.chat.session, "Test question")
			file := fileInput()
			file["download_url"] = raw
			image, _ := json.Marshal(file)
			if f.respond(answer{ID: q.id, Text: "caption", Image: image}) != nil || <-q.result != "caption" {
				t.Fatal("lost caption")
			}
		}
		q, _ := f.ask(f.chat.session, "Test question")
		f.nowAt = f.nowAt.Add(foregroundWait)
		file, _ := json.Marshal(fileInput())
		if f.respond(answer{ID: q.id, Text: "late", Image: file}) != nil {
			t.Fatal("late reply rejected")
		}
		synctest.Wait()
		body, _ := f.collect(firstWatch, "", 0)
		if !strings.HasSuffix(body, "Test question\x00late") || body[0] != 0 || f.picture(body[1:33])[0] != 0 || f.downloads != 1 {
			t.Fatal("bad file removed caption, or untrusted download attempted")
		}
	})
}

func TestPictureDisconnectCancelsPending(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		f := inboxFixture(t)
		f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
			if r.Method != "GET" {
				return f.receive(r)
			}
			<-r.Context().Done()
			return nil, r.Context().Err()
		})
		file, _ := json.Marshal(fileInput())
		var key string
		for i := range 3 {
			q, _ := f.ask(f.chat.session, "Test question")
			if f.respond(answer{ID: q.id, Text: "caption", Image: file}) != nil {
				t.Fatal("answer rejected")
			}
			res := <-q.result
			if i < 2 {
				key = res[1:33]
			} else if res != "caption" {
				t.Fatal("transfer limit")
			}
		}
		f.local("disconnect")
		synctest.Wait()
		if f.fetching != 0 || f.picture(key)[0] != 0 {
			t.Fatal("old session still serving images")
		}
	})
}

func TestPictureSizeAndFormat(t *testing.T) {
	var buf bytes.Buffer
	if err := jpeg.Encode(&buf, image.NewRGBA(image.Rect(0, 0, 1, 4096)), nil); err != nil {
		t.Fatal(err)
	}
	if data := pictureFrame(buf.Bytes(), "image/jpeg"); len(data) != 5+2*320 || pictureFrame(buf.Bytes(), "image/png") != nil {
		t.Fatal("JPEG bounds or MIME")
	}
	buf.Reset()
	if err := png.Encode(&buf, image.NewRGBA(image.Rect(0, 0, 1, 4097))); err != nil {
		t.Fatal(err)
	}
	if pictureFrame(buf.Bytes(), "") != nil {
		t.Fatal("accepted oversized input")
	}
}

func TestPictureUnknownSizeAndRedirect(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		f := inboxFixture(t)
		var buf bytes.Buffer
		if err := png.Encode(&buf, image.NewRGBA(image.Rect(0, 0, 1, 1))); err != nil {
			t.Fatal(err)
		}
		calls := 0
		f.http.Transport = roundTrip(func(r *http.Request) (*http.Response, error) {
			if r.Method != "GET" {
				return f.receive(r)
			}
			calls++
			response := &http.Response{StatusCode: 200, ContentLength: -1, Header: make(http.Header), Body: io.NopCloser(bytes.NewReader(buf.Bytes()))}
			if calls == 1 {
				response.Header.Set("Location", "https://example.com/x")
				response.StatusCode = 302
			} else {
				response.Body = io.NopCloser(io.MultiReader(bytes.NewReader(buf.Bytes()), bytes.NewReader(make([]byte, 8<<20))))
			}
			return response, nil
		})
		file, _ := json.Marshal(fileInput())
		for n := 1; n <= 2; n++ {
			q, _ := f.ask(f.chat.session, "Test question")
			if f.respond(answer{ID: q.id, Text: "caption", Image: file}) != nil {
				t.Fatal("text")
			}
			result := <-q.result
			synctest.Wait()
			if result[33:] != "caption" || f.picture(result[1:33])[0] != 0 || calls != n {
				t.Fatal("redirect or oversized image accepted")
			}
		}
	})
}

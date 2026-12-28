package main

import (
	"bufio"
	"bytes"
	"encoding/json"
	"io"
	"runtime"
	"sync"
)

const confirmTool = "confirm_charm_connection"

func mcpHost() string {
	if runtime.GOOS == "linux" {
		return "Linux computer"
	}
	return "Mac"
}

func schema(fields object, required ...string) object {
	s := object{"type": "object", "properties": fields, "additionalProperties": false}
	if len(required) > 0 {
		s["required"] = required
	}
	return s
}

func fileSchema() object {
	str := object{"type": "string"}
	return schema(object{"download_url": str, "file_id": str, "mime_type": str, "file_name": str}, "download_url", "file_id")
}

func catalog() object {
	str := object{"type": "string"}
	return object{"name": confirmTool,
		"description": "Only for a check without message, reply once using request_id. Set accept_messages=true when the owner has asked you to answer watch messages with reply_to_charm. For include_pet=false use ok without a file. For include_pet=true use standard only for an explicitly verified standard avatar or unavailable if you cannot verify and attach the current dot profile's exact Pet. For pet, attach that original PNG or WebP sheet privately, supplying profile_pet_id from the current Dot profile and sheet_pet_id from the source Pet. Both IDs must match. Omit both IDs and sheet for all other results. Do not assume the active Work pet is the dot avatar. Never create a public share link.",
		"inputSchema": schema(object{"request_id": str, "accept_messages": object{"type": "boolean"}, "result": object{"type": "string", "enum": []string{"ok", "standard", "unavailable", "pet"}}, "profile_pet_id": str, "sheet_pet_id": str, "sheet": fileSchema()}, "request_id", "result"),
		"_meta":       object{"openai/fileParams": []string{"sheet"}},
		"annotations": object{"readOnlyHint": false, "destructiveHint": false, "openWorldHint": true}}
}

func event() object {
	return object{"name": eventName,
		"description": "A connection check or a spoken request from the paired watch. With message, use reply_to_charm. Preserve required approvals. After an interruption check status without repeating the action. Otherwise use confirm_charm_connection.",
		"delivery":    []string{"webhook"}, "inputSchema": schema(object{}),
		"payloadSchema": schema(object{"message": object{"type": "string"}, "request_id": object{"type": "string"}, "include_pet": object{"type": "boolean"}}, "request_id", "include_pet")}
}

type request struct {
	JSONRPC string
	ID      json.RawMessage
	Method  string
	Params  json.RawMessage
}

func (b *bridge) dispatch(req request, callbacks *sync.WaitGroup) (object, int) {
	switch req.Method {
	case "initialize":
		var p struct{ ProtocolVersion string }
		if json.Unmarshal(req.Params, &p) != nil {
			return nil, -32602
		}
		switch p.ProtocolVersion {
		case "2025-03-26", "2025-06-18", "2025-11-25":
		default:
			p.ProtocolVersion = "2025-11-25"
		}
		return object{"protocolVersion": p.ProtocolVersion, "capabilities": object{"tools": object{}, "events": object{}},
			"serverInfo": object{"name": "dot-charm", "version": "0.1.0"}}, 0
	case "ping":
		return object{}, 0
	case "tools/list":
		return object{"tools": []object{catalog(), answerCatalog(), sendCatalog(), recheckCatalog()}}, 0
	case "events/list":
		return object{"events": []object{event()}}, 0
	case "events/subscribe", "events/unsubscribe":
		var p registration
		if json.Unmarshal(req.Params, &p) != nil {
			return nil, -32602
		}
		result, e := b.register(p, req.Method == "events/unsubscribe")
		if e == callbackError {
			return nil, -32015
		}
		if e != nil {
			return nil, -32602
		}
		return result, 0
	case "tools/call":
		var call struct {
			Name      string
			Arguments json.RawMessage
		}
		if json.Unmarshal(req.Params, &call) != nil {
			return nil, -32602
		}
		if call.Name == recheckTool {
			failed := b.requestDestination(call.Arguments, callbacks) != nil
			msg := "Check queued on the " + mcpHost() + ". Wait for the subscribed conversation to confirm it. No message was sent to the watch."
			if failed {
				msg = "Check unavailable or already requested. Do not repeat, change the destination or send an unconfirmed message."
			}
			return object{"isError": failed, "content": []object{{"type": "text", "text": msg}}}, 0
		}
		if call.Name == sendTool {
			m, ok := decodeMessage(call.Arguments)
			failed := !ok || b.send(m) != nil
			msg := "Accepted by the " + mcpHost() + ". Watch storage and display are unconfirmed."
			if failed {
				msg = "Message rejected. Check the active connection, request, watch and message ID. Do not change the destination or retry as a new message."
			}
			return object{"isError": failed, "content": []object{{"type": "text", "text": msg}}}, 0
		}
		if call.Name == answerTool {
			var a answer
			dec := json.NewDecoder(bytes.NewReader(call.Arguments))
			dec.DisallowUnknownFields()
			var check string
			err := dec.Decode(&a)
			if err == nil {
				check, err = b.respond(a)
			}
			failed := err != nil
			msg := "Answer accepted by the " + mcpHost() + "."
			if !failed && check != "" {
				msg += " Optional separate Pet check without message, include_pet=true, request_id " + check + ". If already authorized and free, use confirm_charm_connection once to privately sync this Dot’s verified current Pet. Use unavailable if unsure. Skip if busy or approval is needed. Do not interrupt work or send a message."
			}
			if failed {
				msg = "Answer rejected. Check the request, answer and active watch. Do not repeat the action or send as an independent message."
			}
			return object{"isError": failed, "content": []object{{"type": "text", "text": msg}}}, 0
		}
		if call.Name != confirmTool {
			return nil, -32602
		}
		var r reply
		dec := json.NewDecoder(bytes.NewReader(call.Arguments))
		dec.DisallowUnknownFields()
		var connection string
		err := dec.Decode(&r)
		if err == nil {
			var handled bool
			handled, err = b.queueAutoPet(r, callbacks)
			if !handled && err == nil {
				connection, err = b.confirm(r)
			} else if handled && err == nil {
				msg := "Pet check received. The " + mcpHost() + " will verify it separately. No message is needed."
				return object{"isError": false, "content": []object{{"type": "text", "text": msg}}}, 0
			}
		}
		failed := err != nil
		msg := "Reply received by the " + mcpHost() + "."
		if !failed && connection != "" {
			msg += " Use connection_id " + connection + " only for independent messages authorized for this watch via send_message_to_charm."
		}
		if failed {
			msg = "No matching check or unsupported reply. No watch changes."
		}
		return object{"isError": failed, "content": []object{{"type": "text", "text": msg}}}, 0
	default:
		return nil, -32601
	}
}

func (b *bridge) serve(in io.Reader, out io.Writer) error {
	scanner := bufio.NewScanner(in)
	scanner.Buffer(make([]byte, 4096), 64<<10)
	enc := json.NewEncoder(out)
	var callbacks sync.WaitGroup
	defer callbacks.Wait()
	for scanner.Scan() {
		var req request
		var result object
		code := 0
		if json.Unmarshal(scanner.Bytes(), &req) != nil || req.JSONRPC != "2.0" || req.Method == "" {
			req.ID = nil
			code = -32600
		} else if len(req.ID) == 0 {
			continue
		} else if !(req.ID[0] == '"' || req.ID[0] == '-' || (req.ID[0] >= '0' && req.ID[0] <= '9')) {
			req.ID = nil
			code = -32600
		} else {
			result, code = b.dispatch(req, &callbacks)
		}
		res := object{"jsonrpc": "2.0", "id": req.ID}
		if code == 0 {
			res["result"] = result
		} else {
			fault := object{"code": code, "message": "Request rejected"}
			if code == -32015 {
				fault["data"] = object{"reason": "challenge_failed"}
			}
			res["error"] = fault
		}
		if err := enc.Encode(res); err != nil {
			return err
		}
	}
	return scanner.Err()
}

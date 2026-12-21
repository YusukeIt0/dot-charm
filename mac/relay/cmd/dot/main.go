// Command charm-dot is a single-owner stdio MCP diagnostic. Never put
// this endpoint on a shared tunnel or expose it to the public internet.
package main

import (
	"bufio"
	"bytes"
	"encoding/json"
	"io"
	"os"
	"path/filepath"
	"syscall"
	"time"
)

const confirmTool = "confirm_charm_connection"

func schema(fields object, required ...string) object {
	s := object{"type": "object", "properties": fields, "additionalProperties": false}
	if len(required) > 0 {
		s["required"] = required
	}
	return s
}

func catalog() object {
	str := object{"type": "string"}
	sheet := schema(object{"download_url": str, "file_id": str, "mime_type": str, "file_name": str}, "download_url", "file_id")
	return object{"name": confirmTool,
		"description": "Reply once to a current Dot charm connection check with its request_id. For include_pet=false use ok without a file. For include_pet=true use standard for a standard avatar or unavailable if you cannot verify and attach the current dot profile's exact Pet. Use pet only with that original PNG or WebP sheet, matched by profile Pet ID. Do not assume the active Work pet is the dot avatar. Never create a public share link.",
		"inputSchema": schema(object{"request_id": str, "result": object{"type": "string", "enum": []string{"ok", "standard", "unavailable", "pet"}}, "sheet": sheet}, "request_id", "result"),
		"_meta":       object{"openai/fileParams": []string{"sheet"}},
		"annotations": object{"readOnlyHint": false, "destructiveHint": false, "openWorldHint": true}}
}

func event() object {
	return object{"name": eventName,
		"description": "A one-time connection check started on the owner's Mac. include_pet indicates whether the owner requested their current dot avatar.",
		"delivery":    []string{"webhook"}, "inputSchema": schema(object{}),
		"payloadSchema": schema(object{"request_id": object{"type": "string"}, "include_pet": object{"type": "boolean"}}, "request_id", "include_pet")}
}

type request struct {
	JSONRPC string
	ID      json.RawMessage
	Method  string
	Params  json.RawMessage
}

func (b *bridge) dispatch(req request) (object, int) {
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
		return object{"tools": []object{catalog()}}, 0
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
		if json.Unmarshal(req.Params, &call) != nil || call.Name != confirmTool {
			return nil, -32602
		}
		var r reply
		dec := json.NewDecoder(bytes.NewReader(call.Arguments))
		dec.DisallowUnknownFields()
		failed := dec.Decode(&r) != nil || b.confirm(r) != nil
		msg := "Reply received by the Mac. No watch changes."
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
			result, code = b.dispatch(req)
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

func main() {
	syscall.Umask(0077)
	home, e := os.UserHomeDir()
	if e != nil || !filepath.IsAbs(home) || len(os.Args) != 2 {
		os.Exit(2)
	}
	b := bridge{dir: filepath.Join(home, "Library", "Application Support", "Dot charm", "Dot"), http: client(), now: time.Now}
	switch action := os.Args[1]; action {
	case "serve":
		if b.serve(os.Stdin, os.Stdout) != nil {
			os.Exit(1)
		}
	case "check", "check-pet", "status", "disconnect":
		status, e := b.local(action)
		if e != nil {
			os.Exit(1)
		}
		io.WriteString(os.Stdout, status+"\n")
	default:
		os.Exit(2)
	}
}

# Engine protocol
how a client finds, connects to and talks to a running sentiment-engine. every change to a command or event updates this file in the same commit

### Finding the engine
the engine listens on `127.0.0.1` on a port the OS picks, and writes a per-user discovery file while it runs:

- `%LOCALAPPDATA%\Sentiment\engine.json` (release), `engine-dev.json` (dev builds)

```json
{"port": 54321, "token": "<64 hex characters>", "pid": 4242, "protocol": 1}
```

| Field | Meaning |
|---|---|
| `port` | websocket port on `127.0.0.1` |
| `token` | secret for the handshake, new on every engine start |
| `pid` | engine process id; if no such process runs, the file is stale (engine crashed) |
| `protocol` | protocol version, see [Versioning](#versioning) |

the file is removed on clean shutdown and replaced atomically, so it's never half written. read it quickly and close it (or open with delete sharing), since the engine can't replace it while it's held open

### Connecting
websocket handshake to `ws://127.0.0.1:<port>/` with the header `Authorization: Bearer <token>`

| Status | Why |
|---|---|
| `101` | accepted |
| `400` | not a websocket upgrade |
| `401` | missing or wrong token |
| `403` | has an `Origin` header; browsers always send one and web pages may never reach the engine, so clients must not send it |

handshake must arrive within 30 s and be under 8 KiB

### Messages
[JSON-RPC 2.0](https://www.jsonrpc.org/specification) over websocket text frames, one message per frame, at most 64 KiB. binary frames close the connection (code 1003)

```json
→ {"jsonrpc": "2.0", "id": 1, "method": "engine.ping"}
← {"jsonrpc": "2.0", "id": 1, "result": "pong"}
← {"jsonrpc": "2.0", "id": 2, "error": {"code": -32601, "message": "method not found"}}
```

- `id` is a string, number or null and comes back unchanged; use it to match responses to requests, since events can arrive in between
- a request without `id` is a notification: it runs but never gets a reply, not even an error
- `params` is optional, and an object or array when present
- batch requests (arrays) are not supported and get an invalid request error
- methods are named `area.action` (`engine.ping`), events `area.past_tense` (`clip.saved`)

### Errors
| Code | Meaning |
|---|---|
| `-32700` | parse error: not valid JSON |
| `-32600` | invalid request: not a JSON-RPC 2.0 request, or a batch |
| `-32601` | method not found |
| `-32602` | invalid params |
| `-32603` | internal error: the command failed unexpectedly (details stay in the engine log) |

-32768 to -32000 is reserved by JSON-RPC. engine-specific errors start at 10000, clear of HTTP statuses (100-599) and websocket close codes (1000-4999), in blocks of 1000 per method area: `engine.*` uses 10000-10999, the next area 11000-11999, and so on

| Code | Meaning |
|---|---|
| `10001` | busy: the engine is doing work it won't drop (e.g. recording) |

### Versioning
`protocol` in the discovery file changes whenever a change would break existing clients (a command removed or renamed, a param or result changed incompatibly). adding commands, events, optional params or result fields doesn't change it

never changes, so any client can always stop or identify any engine: the discovery file, the handshake, the message format, `engine.ping` and `engine.shutdown`

version 1 is the first published protocol

---

## Commands

### `engine.ping`
health check; answers without touching capture

- params: none
- result: `"pong"`

### `engine.shutdown`
stops the engine gracefully: the reply is sent first, then every client is closed with code 1001 (going away), the discovery file is removed and the process exits. clients that don't answer the close within 5 s are dropped

- params: none
- result: `null`
- errors: `10001` busy, the engine refused because it is doing work it won't drop. not returned yet, but clients must handle it

## Events
none yet

# sentiment-engine
libobs-based capture/encode engine for Sentiment (IPC control plane)

See [BUILDING.md](BUILDING.md) for setup and build instructions, and [docs/](docs/README.md) for the protocol and internals.

### Roadmap:
- ~~create component for websocket: will act as the server and listen for requests from the client/app. IPC will be two-way~~ (done)
  - ~~before moving to libobs specific impl, check that ping/auth to server works. optionally also create a set of tests that will do the same thing (ping with no engine functionality just to confirm connection)~~ (done: JSON-RPC 2.0 server with token auth, discovery file, graceful shutdown, `sentiment-ctl`, test suite)
- ~~define the Engine Interface Layer (EIL): the level of abstraction we want to expose to the websocket and application (facade design pattern). generic primitive Sentiment engine functions (ie. ArmBuffer, SaveClip, etc.), no libobs types~~ (done: `core::Engine` and its events in `src/core/`, protocol names in the Planned section of [protocol.md](docs/protocol.md))
- ~~read libobs spec and plan what capabilities are needed: implement the Engine Abstraction Layer (EAL) on libobs behind the EIL primitives. Will help avoid issues if backend switches off libobs, or we want fallback engine options (and for debugging and testing).~~ (done: `obs::ObsEngine` on libobs with the replay buffer, recordings, encoder fallback and watchdogs, see [the libobs engine](docs/architecture/obs-engine.md); black-video detection and audio extraction still to come)
- hook up the IPC translator so socket requests call the EIL, and engine events get pushed back to the client
- headless clipping: config load/save, auto-arm buffer on startup, hotkey that calls SaveClip, save notification

---

## Architecture

### Process / Entrypoint
`main`, engine startup/shutdown, config load, logging, single-instance guard, auto-arm buffer from config

### IPC Server
websocket listen, auth/token, JSON-RPC 2.0 request/response, event push to the app ([protocol](docs/protocol.md))

binds port 0 (OS picks a free port) and writes the port + token to a per-user discovery file the client reads (%LOCALAPPDATA%\Sentiment\engine.json, engine-dev.json for dev builds)

clients send the token as `Authorization: Bearer <token>` in the websocket handshake; handshakes with an `Origin` header (browsers) are rejected

after engine is fully functional, optional plan to add OS-native transfer paths for lower latency (although only file paths and commands are sent, not files so it may not be worth the effort; named pipes, unix sockets).

### IPC Translator Component: IPC <-> Interface Layer
- Retrieve info from socket and translate directly to interface function calls
- Turn engine events back into JSON pushes to the client

### Input / Hotkey Component
user-configurable clip hotkey (`save_clip_hotkey` in the [config](docs/configuration.md)), registered globally with Windows, calls SaveClip on the engine directly so clipping works without the client

---

### Engine Core

#### Engine Interface Layer
`core::Engine` in `src/core/`: the abstract facade the socket and hotkeys call, headers only, no libobs types. primitives: arm/disarm buffer, save clip, start/stop recording, status; events go to an `EngineListener`

stops and clip saves are async (they finish in a listener event, as libobs finishes them later), starts may block while encoders start, and save clip never blocks so hotkeys stay instant. list clips and apply settings come with the Media and config steps

#### Engine Abstraction Layer
Implements facade/primitives from EIL (leaving room for different paths). The first implementation is `obs::ObsEngine` on libobs (capture sources, shared encoders with hardware-to-software fallback, replay buffer and recording outputs), described in [the libobs engine](docs/architecture/obs-engine.md). Other recording engines can plug in behind the same interface.

#### Media / Output Component
Where clips land on disk, naming, basic output metadata returned to the app via websocket, save notification (sound/toast)

---

### Engine Utils

#### Platform Layer
OS specific helpers/operations. Windows as current priority, implementation should have multiple OS specific paths in mind with future Linux and MacOS support intended.

---

## Tests
See [TESTING.md](TESTING.md) for running tests and the testing methodology.

---

## License
GPL-2.0-or-later, see [LICENSE](LICENSE). Builds that bundle libobs's FFmpeg are distributed under GPL-3.0-or-later as a whole

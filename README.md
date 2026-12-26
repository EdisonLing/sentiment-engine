# sentiment-engine
libobs-based capture/encode engine for Sentiment (IPC control plane)

sentiment-engine is a headless clipping and recording engine, in the spirit of ShadowPlay or ReLive: it keeps the last moments of your screen in memory and saves them when you press a hotkey. it has no window of its own; apps control it over a local websocket. it is written in C++20 on libobs, the core of OBS Studio, and runs on Windows

## Features
- replay buffer: save the last 30 seconds (up to 10 minutes) as an MP4 with a global hotkey (Ctrl+Alt+F10 by default), named after the game or app
- normal recordings, alongside the buffer, from one capture and one encode
- only a game's or program's window instead of the monitor, when an app asks for it, without loading anything into the game
- one monitor with desktop audio and microphone (devices chosen from the tray, recorded as separate tracks or mixed, with optional noise reduction), scaled to the output size and frame rate you choose
- hardware encoding (NVIDIA, AMD, Intel) with software fallback
- an optional sound when a clip is saved, which stays out of the clips (`save_sound`)
- on-screen indicator ([sentiment-overlay](docs/overlay.md)) that never catches clicks or appears in clips, with optional animations (a border drawn when clipping starts, on exit, and when the recorded display changes), and an option to show it in clips
- [sentiment-launcher](docs/launcher.md): tray icon that shows and pauses clipping, switches the recorded display and audio devices, sets the overlay's corner and when its dot shows, opens the clips folder, runs the engine and overlay, restarts them and starts them at login
- control by apps over [JSON-RPC](docs/protocol.md) on a local websocket, with token authentication; `sentiment-ctl` from the command line
- settings in one [JSON file](docs/configuration.md), changed without a restart (`sentiment-ctl apply-settings`), and log files

## Getting started
to just use it, download `sentiment-<version>-windows-x64.zip` from the releases page, unzip it anywhere and run `bin\64bit\sentiment-launcher.exe`; nothing else to install. Windows may show a SmartScreen warning, as the programs aren't signed yet.

to build it yourself on Windows with Visual Studio 2026, do the one-time setup in [BUILDING.md](BUILDING.md), then run this in x64 Native Tools Command Prompt for VS:

```
cmake --preset default
cmake --build --preset release
build\rundir\Release\bin\64bit\sentiment-launcher.exe
```

the launcher puts a dot by the clock and starts clipping; **Ctrl+Alt+F10** saves the last 30 seconds to `Videos\Sentiment\Clips`

[docs/](docs/README.md) for settings, the protocol and internals; [CHANGELOG.md](CHANGELOG.md) for what changed in each version

## Status
the current version is 0.3.0: clipping and recording work, run from the tray. the protocol and config may still change before 1.0.0

not done yet:
- [ ] later: per-app audio
- [ ] an installer, and signing the programs ([how the release zips are made](docs/development/packaging.md))
- [ ] an output size that follows the monitor
- [ ] benchmarks of capture limits (4K, high frame rates): [the tool](docs/development/performance.md#4k-and-high-frame-rates) is there, the numbers aren't
- [ ] Linux and macOS

## Architecture

### Process / Entrypoint
`main`, engine startup/shutdown, config load, logging, single-instance guard, auto-arm buffer from config

### IPC Server
websocket listen, auth/token, JSON-RPC 2.0 request/response, event push to clients ([protocol](docs/protocol.md))

binds port 0 (OS picks a free port) and writes the port + token to a per-user discovery file the client reads (%LOCALAPPDATA%\Sentiment\engine.json, engine-dev.json for dev builds)

clients send the token as `Authorization: Bearer <token>` in the websocket handshake; handshakes with an `Origin` header (browsers) are rejected

after engine is fully functional, optional plan to add OS-native transfer paths for lower latency (although only file paths and commands are sent, not files so it may not be worth the effort; named pipes, unix sockets).

### IPC Translator Component: IPC <-> Interface Layer
- Retrieve info from socket and translate directly to interface function calls
- Turn engine events back into JSON pushes to the client

### Launcher
`sentiment-launcher` supervises the engine and the overlay as separate processes ([launcher](docs/launcher.md))

### Overlay
`sentiment-overlay`, a separate process and a client of the engine like any other, draws the indicator ([overlay](docs/overlay.md))

### Input / Hotkey Component
user-configurable clip hotkey (`save_clip_hotkey` in the [config](docs/configuration.md)), registered globally with Windows and also watched for in the keyboard's raw input (games can turn registered hotkeys off), calls SaveClip on the engine directly so clipping works without the client

---

### Engine Core

#### Engine Interface Layer
`core::Engine` in `src/core/`: the abstract facade the socket and hotkeys call, headers only, no libobs types. primitives: arm/disarm buffer, save clip, start/stop recording, status; events go to an `EngineListener`

stops and clip saves are async (they finish in a listener event, as libobs finishes them later), starts may block while encoders start, and save clip never blocks so hotkeys stay instant. listing clips reads the clip folder each time. changed settings are applied by `app::SettingsApplier`, as they reach more than the engine (the hotkey, the save sound)

#### Engine Abstraction Layer
Implements facade/primitives from EIL (leaving room for different paths). The first implementation is `obs::ObsEngine` on libobs (capture sources, shared encoders with hardware-to-software fallback, replay buffer and recording outputs), described in [the libobs engine](docs/architecture/obs-engine.md). Other recording engines can plug in behind the same interface.

#### Media / Output Component
Where clips land on disk and what is reported about them: today clips named after the app being recorded, the path and length in `clip.saved`, a notice in the overlay and an optional sound. more metadata is planned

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

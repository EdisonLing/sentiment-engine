# Test suite architecture
how the tests are built and why. for running and adding tests see [TESTING.md](../../TESTING.md)

### Layout
one GoogleTest executable per layer, `sentiment-<layer>-tests`, linking only that layer's library and what its tests call directly, so each layer is proven to build without the layers above it. CTest discovers every test (`gtest_discover_tests`), labels it with its layer for `ctest -L`, and gives it a 30 s timeout so a hang fails instead of blocking. it asks the programs for their tests when it runs (`DISCOVERY_MODE PRE_TEST`), not right after linking: on a machine busy building, a program can take longer to start than the time CMake gives it, which would fail the build

```
tests/
  <component>_test.cpp   one file per component, named after it
  test_client.hpp        shared helpers (header-only, test code only)
  temp_directory.hpp
  test_main.cpp          the entry point of every test program
  blocking_reader.hpp
```

tests mirror the engine's layers, lowest first:

| Layer (label) | Library | Executable | Tests |
|---|---|---|---|
| core | `sentiment-core` | `sentiment-core-tests` | `engine_interface`, `event_fan_out`, `picture_size` (the size a screen is recorded at), `test_main` (failure dialogs stay off) |
| platform | `sentiment-platform` | `sentiment-platform-tests` | `instance_lock`, `named_event` (raising an event from another handle), `secure_random`, `filesystem` (known folders, atomic replace), `audio_devices`, `hotkey` (the combination text and what it refuses, the keyboard read only while a hotkey exists, and still read after its keys change), `hotkey_tracker` (the combination in raw key events, and a press seen twice counted once), `process`, `processes` (the list of them, and names compared without case), `engine_locks` (refusing while an engine runs, and keeping one from starting), `monitors` (each monitor listed once, one primary), `child_process` (starting, ending and tying programs to their parent, using a stand-in), `login_item` (start at login, in a key of the test's own), `sound_player` (never waits for a sound to end), `program_log` (copying output to files, a failing console, removing old logs), `visible_app` (a program's name from its file, a quick answer for every monitor), `program_window` (nothing is made up about windows that aren't there, and a handle for waiting can't end a program) |
| ipc | `sentiment-ipc` | `sentiment-ipc-tests` | `handshake`, `json_rpc`, `translator` (over a `FakeEngine`, including the monitor commands and every kind of capture target), `event_publisher`, `discovery`, `session`, `listener`, `engine_client`, `engine_follower` (connects, follows events and reconnects, against the real server over a fake engine), `ipc_integration` (server + real translator + discovery file) |
| app | `sentiment-app` | `sentiment-app-tests` | `console_listener` (the lines printed for engine events, from several threads), `clip_sound_listener` (one sound per saved clip, none when it would be recorded, short and quiet sounds), `settings_applier` (which changed settings are used at once, start the buffer over, wait for a recording or need a restart, and following the monitor's size), `size_change_watch` (when a changed size is there to stay) |
| config | `sentiment-config` | `sentiment-config-tests` | `engine_config` (every key, defaults, round trip, each refusal, first-run file creation) |
| launcher | `sentiment-launcher-lib` | `sentiment-launcher-tests` | `restart_policy`, `program_supervisor` (restart, give up and stop rules, with a fake program and clock), `windows_program` (real processes, using the stand-in), `engine_commands`, `engine_activity` (what is known from the status and events), `launcher_settings` (the saved choices, changes made by other programs, the overlay's command line and the clips folder), `launcher_controller` (menu, display, audio and overlay submenus, icon colour, restart, quit and end of session), `tray_icon` (quit, end of session, errors kept from Windows) |
| overlay | `sentiment-overlay-lib` | `sentiment-overlay-tests` | `border_animation` (timing and edges), `overlay_state` (what is drawn from the engine's status and events), `overlay_options` (the command line), `overlay_area` (which monitor it sits on), `badge_image` (what is drawn, pixel by pixel, and where) |
| overlay (+ live) | `sentiment-overlay-lib` | `sentiment-overlay-live-tests` | `border_window_live` (the border windows: click-through, out of captures, hidden and no timer left after a play), `overlay_window_live` (a real window: click-through, topmost, never focused, excluded from captures) |
| ctl | `sentiment-control` | `sentiment-ctl-tests` | `control` (sentiment-ctl's logic: every command against the real translator over a fake engine) |
| benchmark | `sentiment-benchmark` | `sentiment-benchmark-tests` | `capture_measurement` (the benchmark's command line, its table, and which of Windows's counters count; the measuring itself isn't tested) |
| obs | `sentiment-obs` | `sentiment-obs-tests` | `encoder_choice`, `encoder_load` (when the encoder counts as too slow), `audio_choice`, `app_audio` (how the sound is divided between the desktop audio and the programs with a track), `clip_name` (what a clip's file name can't hold), `clip_folder` (which files are listed, in what order and pages), `monitor_choice` (the named monitor, or the primary one standing in), `monitor_size` (the size of each monitor and of the chosen one), `target_view` (when the window, the monitor or both are shown), `stop_reason`, `output_lifecycle`, `clip_save_lifecycle`, `event_thread`, `output_reaper`, `file_finisher`, `mp4_duration`, `obs_engine`, `recording_path`, `sound_mixer` (adding the captures of a program's processes up) (pure logic and threads, with stand-in outputs for the engine; only libobs's headers, never its DLLs) |
| platform (+ live) | `sentiment-platform` | `sentiment-platform-live-tests` | `hotkey_live` (a registered hotkey, pressed with real key input: once per press, refused when taken, freed when destroyed; needs an unlocked desktop: it is skipped while the PC is locked) |
| obs (+ media) | `sentiment-obs` | `sentiment-obs-media-tests` | `audio_extractor` (taking the audio out of small generated MP4 files with FFmpeg: exact packets, every track in order, no partial files left, the media deleted only after success; needs its DLLs from the libobs runtime, never starts libobs) |
| obs (+ live) | `sentiment-obs` | `sentiment-obs-live-tests` | `obs_context` (libobs startup, required plugins, clean shutdown), `capture_encoder` (capture sources, audio mixes, noise reduction, the engine's own sound left out and a program's captured alone and with its helpers, and every other program's kept in the desktop audio, using a tone too quiet and high to hear, encoder set, monitor ids matching the platform's), `obs_engine_live` (the engine on real capture and encoders, including that a saved clip has the configured size and a real picture, decoded with FFmpeg, as black or flat frames mean screen capture failed: saved MP4 clips and recordings with hardware and software encoding, a clip cut off by a disarm, clean destruction, the audio extracted when the monitor is missing, the audio tracks of clips and recordings, switching between monitors with the buffer armed, a recording that starts at once while the buffer runs, the picture and encoders changed while it runs; they record for a few seconds each), `target_capture_live` (a stand-in's window captured in place of the monitor: behind other windows, minimized, replaced by a later one, closed; its windows open behind all others and never take the focus) |

labels name only the test's own layer, not the layers it builds on: those are listed by hand when running (`-L "ipc|ctl"`), since nothing derives them from the build graph

tests that start libobs are also labeled `live`: they need a GPU, a display and capture devices, so machines without them (CI runners) skip them with `-LE live`. they live in their own executable, built into the libobs runtime folder (`build/rundir/<config>/bin/64bit`, see [BUILDING.md](../../BUILDING.md#dependencies)) since Windows looks for DLLs next to the exe. their tests are listed when CTest runs too, so a build never depends on loading libobs. they run one at a time (`RUN_SERIAL`): libobs is one per process, and parallel tests would compete for the GPU's encoder sessions. each takes a second or two, mostly libobs starting, and a few seconds more when it records. libobs can be started only once per process (a second start is refused, see `ObsContext`), and CTest runs every test in its own process, so to run one by hand give `--gtest_filter` a single test, never the whole executable

### No dialogs
`sentiment_add_layer_tests` links every test program with the same `main` (`tests/test_main.cpp`), so a new one needs nothing extra. it turns off the boxes Windows and the C runtime show for a crash, `abort()`, `assert` or a debug runtime check: the test fails at once with the message on stderr instead of waiting for a click until its timeout

it can't cover a program that never reaches `main`. if a test run is cut off without ending it (for example its terminal is closed), `ctest` can keep starting programs that fail to load (`0xc0000142`), each with a box: end `ctest.exe`

### Layer boundaries
every library exports all of `src/`, so the compiler alone would let a layer include one above it. the `LayerIncludes` test (`tests/check_layer_includes.cmake`, labeled with every layer) reads each `#include` in `src/` and fails on any edge outside its rules: core and platform include only themselves, ipc may use platform and core, ctl may use ipc and platform, app may use config and core, overlay and launcher may use ipc, platform and core, obs may use core and platform, and `src/main.cpp` may use anything since it wires the layers together. a new folder in `src/` fails until it gets a rule. this is the same idea as Chromium's `checkdeps`

### Real pieces, not fakes
network tests run the real `Session`/`Listener` over loopback (`127.0.0.1`, port 0) instead of mocking sockets: the bugs worth catching live in the real async code (ordering, lifetimes, timeouts). nothing is faked yet; the IPC translator will be tested against `FakeEngine`, a hand-written engine that fires listener events from its own thread like a real backend (GoogleMock's call expectations fit that async behavior poorly)

### Threads
the server side is async (an `io_context` on a background `std::jthread`); the test thread drives it with blocking clients (`TestClient`, `EngineClient`) and checks results. `TearDown` calls `stop()` on the `io_context` so the thread ends and joins before the fixture is destroyed

some tests need a second thread on purpose: Windows mutexes are recursive per thread, so `InstanceLock` is tried from another thread to look like another process

### Waiting
async results (a session freed, a shutdown finished) are awaited with a bounded poll: check every 10 ms, give up after 5 s. a missing result fails the test in seconds instead of hanging, and a working one passes in milliseconds. fixed sleeps are avoided because they are both slow and flaky

timeouts that would make tests slow are injectable: `Session` takes its handshake timeout, `Listener::stop` its grace period, `EngineClient` its timeout. tests pass milliseconds; the engine uses the real defaults

### Isolation
tests never share state with each other or with a running engine:
- ports: always port 0, so the OS picks a free one
- files: `TempDirectory` per test, never the real `%LOCALAPPDATA%\Sentiment`
- named mutexes: names include the test name and process id
- tokens: `kTestToken`, never a real engine's

### Proving tests work
a test that can't fail is worse than none. critical tests are checked by mutation: break the code it guards (remove the retry, skip the flush before close, call a callback inline) and confirm the test fails, then restore. when the code can't be broken observably (e.g. Beast already enforces the same limit) the test stays and its comment says so

critical tests carry a `guards against / expected / how` comment, so a reader knows what a failure means

### Not automated
checked by hand when the code they cover changes:
- Ctrl+C handling (signals can't be sent from the test runner): one Ctrl+C shuts down and removes the discovery file; a second one during shutdown exits at once
- a full engine process stopped by `sentiment-ctl stop`, then relinked
- a dev engine started while another runs: the old one exits with code 0 and the new one takes over; while the old one records, the new one exits with code 3 and the recording goes on
- a client that isn't built on Beast (PowerShell `ClientWebSocket`), to catch interop issues like stray headers

## Checking the release package
`scripts\make-package.ps1` ends with `scripts\check-package.ps1` on the unpacked zip ([what it guards](packaging.md#what-the-check-guards)). it is not part of `ctest`, since it needs a Release build and the zip

## Checking the programs together
`scripts\check-launcher.ps1` runs the built launcher, engine and overlay as a user would: it checks the exit code for broken settings (setting your settings file aside for a moment), starts them, checks that second copies of the programs are refused without making a log (not the engine in a Debug build, where a second one takes over), saves a clip, records, kills the engine and then the launcher, quits, and checks each result. it is not part of `ctest`, since it needs an unlocked desktop, takes over the dev engine and captures the screen (it deletes the files it makes). run it before a release. with `-PressKeys` it also presses your clip hotkey (read from the settings file) and checks that a clip is saved, which covers the path from the keyboard to the engine; the keys reach the focused window too, and it needs a desktop that accepts input


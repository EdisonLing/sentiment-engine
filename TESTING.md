# Testing sentiment-engine
GoogleTest + CTest. make a debug build first (see [BUILDING.md](BUILDING.md#test)), run from the repo root in x64 Native Tools Command Prompt for VS

### Run all tests
```
ctest --preset debug
```

### Run some tests
by layer: `ctest --preset debug -L ipc` (layers: `core`, `platform`, `ipc`, `ctl`, `obs`, `overlay`, `launcher`). `-L` is a regex, so labels never contain one another; `-L "^ipc$"` matches exactly

tests that need a GPU, a display and capture devices are also labeled `live`; skip them with `-LE live` (e.g. on a machine without a GPU)

several layers (regex): `ctest --preset debug -L "platform|ipc|ctl"`. while working on a layer, run it and the layers above it (platform <- ipc <- ctl; platform <- obs; core <- ipc once the translator calls the engine, core <- obs once `ObsEngine` implements it); run everything before committing

by name (regex): `ctest --preset debug -R ListenerTest`

or with a GoogleTest filter: `build\tests\Debug\sentiment-ipc-tests.exe --gtest_filter=TranslatorTest.*` (tests that load libobs are in `build\rundir\Debug\bin\64bit\`)

every run ends with the time per label (`Label Time Summary`), to see which layers are slow

Visual Studio: Test > Test Explorer

### Adding tests
tests live in `tests/`, add the `.cpp` to its layer's `sentiment_add_layer_tests` in `tests/CMakeLists.txt`. each `TEST` is picked up by CTest automatically and labeled with the layer

don't write a `main`: the function links the shared one, which makes crashes and failed assertions print instead of opening a dialog

### Memory checks
the same tests, built with AddressSanitizer: a read or write outside its memory, or after it was freed, stops the test with a report. the build is separate, in `build-asan`
```
cmake --preset asan
cmake --build --preset asan
ctest --preset asan -LE live
```
it doesn't look for leaks (AddressSanitizer can't on Windows)

### Code analysis
MSVC's `/analyze` and clang-tidy read the engine's code while building it, in `build-analyze`. a finding fails the build; `-k 0` goes on to show the others
```
cmake --preset analyze
cmake --build --preset analyze -- -k 0
```
`.clang-tidy` lists the checks and why some are off. fix a finding, or, when it is wrong, put `// NOLINTNEXTLINE(<check>): <why>` above the line. the tests aren't analyzed: GoogleTest's macros set the checks off

both run on GitHub for every push ([docs/development/ci.md](docs/development/ci.md))

how the suite is put together and why: [docs/development/testing.md](docs/development/testing.md)

### Test helpers
in `tests/`, header-only:
- `TestClient` (`test_client.hpp`): blocking websocket client; sends `kTestToken` unless told otherwise, `try_handshake` returns the HTTP status instead of throwing
- `TempDirectory` (`temp_directory.hpp`): empty folder per test, deleted afterwards
- `BlockingReader` (`blocking_reader.hpp`): holds a file open without delete sharing, like a careless reader

### Conventions
- tests never touch the real `%LOCALAPPDATA%\Sentiment`; use `TempDirectory`
- servers bind port 0 and run their `io_context` on a `std::jthread`; `TearDown` stops it
- wait on async results with a bounded poll (e.g. `wait_for_session_end`, 5 s), never a fixed sleep
- critical tests get a `guards against / expected / how` comment
- a test for a fix should fail with the fix reverted (mutation check); if it can't, say why in its comment

---

## Appendix: Testing Methodology
testing pyramid: mostly fast unit tests, fewer integration tests, a handful of end-to-end. each engine layer adds its own tests as it gets built

| Type | Checks | Here |
|---|---|---|
| Unit | one function/class on its own | JSON-RPC dispatcher, `Translator`, handshake checks, later config parsing, clip naming |
| Integration | several real pieces together | websocket round trip, client connecting via the discovery file |
| Mock/contract | one layer against a fake of the next | IPC translator vs `FakeEngine`, one suite run against every EAL backend |
| End-to-end | real exe driven by a real client | launch engine, connect, save a clip, check the file |
| Regression | test added with each bug fix | from the first bug on |
| Performance | speed/memory, fails on regressions | SaveClip latency, encode throughput (Google Benchmark) |
| Fuzz | random/malformed input against parsers | JSON command parser (every message is untrusted) |

alongside: AddressSanitizer, static analysis (clang-tidy, MSVC `/analyze`), CI running everything but the live tests on every push

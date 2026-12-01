# Test suite architecture
how the tests are built and why. for running and adding tests see [TESTING.md](../../TESTING.md)

### Layout
one GoogleTest executable per layer, `sentiment-<layer>-tests`, linking only that layer's library and what its tests call directly, so each layer is proven to build without the layers above it. CTest discovers every test (`gtest_discover_tests`), labels it with its layer for `ctest -L`, and gives it a 30 s timeout so a hang fails instead of blocking

```
tests/
  <component>_test.cpp   one file per component, named after it
  test_client.hpp        shared helpers (header-only, test code only)
  temp_directory.hpp
  blocking_reader.hpp
```

tests mirror the engine's layers, lowest first:

| Layer (label) | Library | Executable | Tests |
|---|---|---|---|
| core | `sentiment-core` | `sentiment-core-tests` | `engine_interface` |
| platform | `sentiment-platform` | `sentiment-platform-tests` | `instance_lock`, `secure_random`, `filesystem`, `process` |
| ipc | `sentiment-ipc` | `sentiment-ipc-tests` | `handshake`, `json_rpc`, `translator`, `discovery`, `session`, `listener`, `engine_client`, `ipc_integration` (server + real translator + discovery file) |
| ctl | `sentiment-control` | `sentiment-ctl-tests` | `control` (sentiment-ctl's logic) |

labels name only the test's own layer, not the layers it builds on: those are listed by hand when running (`-L "ipc|ctl"`), since nothing derives them from the build graph

### Real pieces, not fakes
network tests run the real `Session`/`Listener` over loopback (`127.0.0.1`, port 0) instead of mocking sockets: the bugs worth catching live in the real async code (ordering, lifetimes, timeouts). nothing is mocked yet; GoogleMock comes in with the Engine Interface Layer, where the IPC translator is tested against a fake engine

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
- a client that isn't built on Beast (PowerShell `ClientWebSocket`), to catch interop issues like stray headers

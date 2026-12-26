# Building sentiment-engine

Windows is the only supported platform for now (Linux and macOS planned).

## Prerequisites

- Windows 10/11 x64
- Visual Studio 2026 (Community is fine) with the "Desktop development with C++" workload, keeping its default components (they include CMake and vcpkg) and the Windows 11 SDK 10.0.26100. Earlier Visual Studio versions can't build libobs as the script sets it up
- Git: `winget install Git.Git`

Run every command below in **x64 Native Tools Command Prompt for VS** (Start menu). "Developer PowerShell for VS" targets 32-bit by default, which doesn't work here.

## Set up (once)

Get the source, then build libobs, the core of OBS Studio:

```
git clone https://github.com/EdisonLing/sentiment-engine.git
cd sentiment-engine
powershell -ExecutionPolicy Bypass -File scripts\build-libobs.ps1
setx SENTIMENT_LIBOBS_DIR C:\dev\obs-studio\install_sentiment
```

The script clones OBS Studio at the pinned release into `C:\dev\obs-studio` (`-SourceDir` to change it, and use that folder in the `setx` line), builds libobs and its plugins without the OBS interface, and installs them with the DLLs they need. It takes a while. Rerun it after it changes (e.g. a new OBS release).

**Close the prompt (and Visual Studio) and open it again** after `setx`, or the build won't see the setting.

## Build

From the repository folder:

```
cmake --preset default
cmake --build --preset release
```

The first configure takes a few minutes while vcpkg builds the dependencies; later runs use its cache. The Visual Studio prompt points `VCPKG_ROOT` at the vcpkg that comes with it, so there is nothing else to install.

This is the optimized build, in `build\rundir\Release`: the one to use, and the one clients look for. To work on the engine, `--preset debug` on the build line makes a debug build in `build\rundir\Debug`. It can run beside a release build, because its settings and [discovery file](docs/protocol.md) have names of their own (`engine-config-dev.json`, `engine-dev.json`), so a client that only looks for `engine.json` doesn't find it.

## Run

```
build\rundir\Release\bin\64bit\sentiment-launcher.exe
```

That is all it takes. The launcher has no window: it puts a dot in the notification area (by the clock, possibly under `^`) and starts the engine and the on-screen indicator. Clipping starts at once; **Ctrl+Alt+F10** saves the last 30 seconds to `Videos\Sentiment\Clips`. Click the dot to pick the display, record, or Exit. See [docs/launcher.md](docs/launcher.md), and [docs/configuration.md](docs/configuration.md) for settings.

Exit it before building again, or the build can't replace the running programs (`build\rundir\Release\bin\64bit\sentiment-launcher.exe --quit` does the same).

### Running the parts by hand

All the programs are in the same folder, because libobs finds its data and plugins relative to it; they can be started from any current folder.

- `sentiment-engine.exe`: the engine in a console. It reads its config on start (created with defaults on the first run), arms the replay buffer, and prints a line for each clip saved. Stop it with Ctrl+C or `sentiment-ctl.exe stop`. A Debug engine started while another Debug engine runs (from another folder, say) stops that one and takes its place, unless it is recording; a Release engine refuses to start instead (exit code 3)
- `sentiment-ctl.exe`: `stop`, `watch` (print events as they arrive), `ping`, `status`, `arm`, `disarm`, `save`, `apply-settings`, `clips`, `start-recording`, `stop-recording`; run it with no arguments for the list
- `sentiment-overlay.exe`: the engine's state in a corner of the screen ([docs/overlay.md](docs/overlay.md))

## Test

The tests run on the debug build:

```
cmake --build --preset debug
ctest --preset debug
```

Add `-LE live` to skip the tests that record the screen and need a GPU.

See [TESTING.md](TESTING.md) for more.

## Visual Studio

Open the repository folder with File > Open > Folder. Visual Studio reads `CMakePresets.json`; select the "Default (vcpkg)" configuration, choose `sentiment-launcher.exe` (or `sentiment-engine.exe`, to debug the engine) as the startup item, and press F5.

## Dependencies

Managed by vcpkg in manifest mode (`vcpkg.json`) and installed automatically on configure. Versions are pinned by the baseline in `vcpkg-configuration.json`.

- Boost.Beast: WebSocket server for the IPC control plane
- Boost.JSON: discovery file and IPC messages (compiled into our programs, not used as vcpkg's DLL)
- GoogleTest: test framework

libobs (GPL-2.0-or-later) is pinned by `scripts\build-libobs.ps1`. The build copies its runtime (DLLs, data, plugins) into `build\rundir\<config>\`, and everything that loads libobs runs from `bin\64bit` there. The runtime includes OBS's prebuilt FFmpeg (GPL-3.0-or-later), x264 (GPL-2.0-or-later), libcurl (curl), librist (BSD-2-Clause), SRT (MPL-2.0) and zlib (zlib); libobs's CMake package also uses SIMDe's headers (MIT). The engine links FFmpeg's libavformat, libavcodec and libavutil from the same obs-deps (the script copies their headers and import libraries next to libobs's).

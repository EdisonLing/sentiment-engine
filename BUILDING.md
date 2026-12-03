# Building sentiment-engine

Windows is the only supported platform for now (Linux and macOS planned).

## Prerequisites

- Windows 10/11 x64
- Visual Studio 2022 or newer with the "Desktop development with C++" workload (Community is fine)
- CMake 3.28+: included with the Visual Studio C++ workload (on PATH in Developer PowerShell)
- Git: `winget install Git.Git`
- vcpkg, with the `VCPKG_ROOT` environment variable pointing to it:
  ```
  git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
  C:\dev\vcpkg\bootstrap-vcpkg.bat -disableMetrics
  ```
  Then set `VCPKG_ROOT` to `C:\dev\vcpkg` (any location works) and restart your terminal.
- libobs, built from source by `scripts\build-libobs.ps1` (in Developer PowerShell for VS, from the repository root):
  ```
  powershell -ExecutionPolicy Bypass -File scripts\build-libobs.ps1
  setx SENTIMENT_LIBOBS_DIR C:\dev\obs-studio\install_sentiment
  ```
  The script clones OBS Studio at the pinned release into `C:\dev\obs-studio` (`-SourceDir` to change it), builds libobs and its plugins without the OBS interface, and installs them with the DLLs they need. The first build takes a while; restart your terminal and Visual Studio after `setx`. Rerun the script after it changes (e.g. a new OBS release).

## Build

From the repository root, in "Developer PowerShell for VS" (Start menu; the Ninja generator needs its compiler environment):

```
cmake --preset default
cmake --build --preset debug
```

Use `--preset release` for an optimized build. The first configure takes a few minutes while vcpkg builds the dependencies; later runs use its cache.

## Run

```
build\rundir\Debug\bin\64bit\sentiment-engine.exe
```

All the programs are built into that folder, because libobs finds its data and plugins relative to it; the engine can be started from any current folder. It reads its config on start (created with defaults on the first run, see [docs/configuration.md](docs/configuration.md)), arms the replay buffer, and prints a line for each clip saved.

Stop it with Ctrl+C, or from another terminal with `build\rundir\Debug\bin\64bit\sentiment-ctl.exe stop`. If a build fails to link because `sentiment-engine.exe` is in use, run that command first. `sentiment-ctl` also has `watch` (print events as they arrive), `ping`, `status`, `arm`, `disarm`, `save`, `start-recording` and `stop-recording`; run it with no arguments for the list.

`build\rundir\Debug\bin\64bit\sentiment-overlay.exe` shows the engine's state in a corner of the screen (see [docs/overlay.md](docs/overlay.md)).

`sentiment-launcher.exe` in the same folder runs both for you from the notification area (see [docs/launcher.md](docs/launcher.md)). Close it with `--quit` before building, or the build can't replace the running programs.

## Test

```
ctest --preset debug
```

See [TESTING.md](TESTING.md) for more.

## Visual Studio

Open the repository folder with File > Open > Folder. Visual Studio reads `CMakePresets.json`; select the "Default (vcpkg)" configuration, choose `sentiment-engine.exe` as the startup item, and press F5.

## Dependencies

Managed by vcpkg in manifest mode (`vcpkg.json`) and installed automatically on configure. Versions are pinned by the baseline in `vcpkg-configuration.json`.

- Boost.Beast: WebSocket server for the IPC control plane
- Boost.JSON: discovery file and IPC messages
- GoogleTest: test framework

libobs (GPL-2.0-or-later) is pinned by `scripts\build-libobs.ps1`. The build copies its runtime (DLLs, data, plugins) into `build\rundir\<config>\`, and everything that loads libobs runs from `bin\64bit` there. The runtime includes OBS's prebuilt FFmpeg (GPL-3.0-or-later), x264 (GPL-2.0-or-later), libcurl (curl), librist (BSD-2-Clause), SRT (MPL-2.0) and zlib (zlib); libobs's CMake package also uses SIMDe's headers (MIT). The engine links FFmpeg's libavformat, libavcodec and libavutil from the same obs-deps (the script copies their headers and import libraries next to libobs's).

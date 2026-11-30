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

## Build

From the repository root, in "Developer PowerShell for VS" (Start menu; the Ninja generator needs its compiler environment):

```
cmake --preset default
cmake --build --preset debug
```

Use `--preset release` for an optimized build. The first configure takes a few minutes while vcpkg builds the dependencies; later runs use its cache.

## Run

```
build\Debug\sentiment-engine.exe
```

Stop it with Ctrl+C, or from another terminal with `build\Debug\sentiment-ctl.exe stop`. If a build fails to link because `sentiment-engine.exe` is in use, run that command first. `sentiment-ctl ping` checks that the engine is responding.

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

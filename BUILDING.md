# Building sentiment-engine

Windows is the only supported platform for now (Linux and macOS planned).

## Prerequisites

- Windows 10/11 x64
- Visual Studio 2022 or newer with the "Desktop development with C++" workload (Community is fine)
- CMake 3.28+: `winget install Kitware.CMake`
- Git: `winget install Git.Git`

## Build

From the repository root:

```
cmake -S . -B build
cmake --build build --config Debug
```

Use `--config Release` for an optimized build.

## Run

```
build\Debug\sentiment-engine.exe
```

## Visual Studio

Open the repository folder with File > Open > Folder. Visual Studio picks up `CMakeLists.txt` directly; select `sentiment-engine.exe` as the startup item and press F5.

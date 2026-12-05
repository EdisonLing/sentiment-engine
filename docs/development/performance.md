# performance
what has been measured, what was changed because of it, and how to measure again. add a section for each change, with numbers from before and after on the same machine

## how to measure
- always a Release build (`cmake --build --preset release`); Debug times say little
- engine startup: run `sentiment-engine.exe` from a script that stamps each line it prints, up to `listening`; discard the first run, which fills the file cache
- time until the launcher and overlay reach the engine: add a temporary line printing `GetTickCount64()` before `controller.start` and in each `connected` callback, start the launcher, read the three numbers from the logs, and take the lines out again
- idle cost: the change in each process's `TotalProcessorTime` over 30 s with the buffer armed

the numbers below are from one PC (Windows 11, AMD Radeon RX 9070 XT with the AMF encoder, three monitors, 4K primary captured at 1080p60), medians of 7 or 8 runs. they compare changes; they aren't promises for other machines

## baseline (2026-12-05)
| what | time or cost |
|---|---|
| engine start to `listening` | 435 ms, of which about 355 ms is libobs starting its video |
| engine asked to stop until its process ends | 560 ms |
| listing monitors (tray menu, overlay once a second) | 1 ms |
| listing both kinds of audio devices (tray menu) | 6 ms |
| idle CPU, engine (armed) / launcher / overlay | about 11% / under 0.5% / under 0.5% of one core |
| memory, engine / launcher / overlay | 135 / 14 / 16 MB with a nearly empty buffer |

none of these but the first two is worth changing: the menu's cost can't be noticed, and the engine's idle CPU is capture and encoding

## reaching a new engine sooner (2026-12-05)
the launcher and overlay tried to reach the engine once a second. at startup their first try came before the engine was listening, so they sat dark for most of a second although it was ready after 435 ms. `EngineFollower` now tries every 100 ms for 5 s after it starts or loses an engine, then once a second as before, so an absent engine costs nothing more

| from the launcher starting its programs | before | after |
|---|---|---|
| launcher connected | 860 ms | 508 ms |
| overlay connected | 1047 ms | 539 ms |

idle CPU didn't change

## not measured yet
- from the clip hotkey to the file being written. saving writes already encoded video, so it should grow with the buffer's length
- 4K and high frame rate capture

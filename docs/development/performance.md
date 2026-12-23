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

## the start animation (2026-12-06)
the border animation ([overlay](../overlay.md#start-animation)) runs in the overlay process, which is idle otherwise, so it can't slow the engine's capture or encoding. what it costs the overlay is measured by starting the overlay 8 times against a running engine with `--start-animation off` and with `border`, and reading its `TotalProcessorTime` 3 s after each start (the animation is about 2 s) and again over the next 10 s; the whole run was repeated twice

the first version moved and repainted all four windows on every frame (about 66 a second). during the half second the whole border stays, nothing moves, so a window that hasn't changed is now left alone

| overlay CPU | first 3 s, off | first 3 s, border | next 10 s |
|---|---|---|---|
| before | 37 ms | 365 to 440 ms | about 20 to 30 ms, with or without |
| after | 37 to 41 ms | 244 to 277 ms | about 18 to 23 ms, with or without |

so a play costs about 200 to 240 ms of CPU once (about 10% of one core for 2 s), and nothing between plays. the cost is the windows being resized, which Windows composes on the GPU. it was left there: it is paid once per start, outside the engine, and a smoother way (one layered window redrawn each frame) would cost more on a 4K screen

## microphone noise reduction (2026-12-23)
`microphone_noise_reduction` runs libobs's RNNoise filter on the microphone. libobs runs it on the thread that delivers the sound, so its cost was measured with a small program that gives a libobs source 200 s of made-up sound (hiss, with and without a voice-like tone) as fast as it can, with and without the filter, and reads the thread's CPU time (`GetThreadTimes`); three runs of each. libobs is the same RelWithDebInfo build the engine ships with

| CPU per second of sound | without | with |
|---|---|---|
| hiss | 0.1 ms | 27 to 32 ms |
| hiss and voice | 1.2 to 1.6 ms | 29 to 30 ms |

so it costs about 3% of one core while the engine runs, next to about 11% for capture and encoding, and nothing when off. the hiss alone came out 16 dB quieter. the filter handles both channels of libobs's stereo sound, also for a mono microphone, so half of the cost could go if libobs filtered mono as mono. it stays off by default: it changes the sound for good, and a quiet room doesn't need it

## not measured yet
- from the clip hotkey to the file being written. saving writes already encoded video, so it should grow with the buffer's length
- 4K and high frame rate capture

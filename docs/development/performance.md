# performance
what has been measured, what was changed because of it, and how to measure again. add a section for each change, with numbers from before and after on the same machine

## how to measure
- always a Release build (`cmake --build --preset release`); Debug times say little
- engine startup: run `sentiment-engine.exe` from a script that stamps each line it prints, up to `listening`; discard the first run, which fills the file cache
- time until the launcher and overlay reach the engine: add a temporary line printing `GetTickCount64()` before `controller.start` and in each `connected` callback, start the launcher, read the three numbers from the logs, and take the lines out again
- idle cost: the change in each process's `TotalProcessorTime` over 30 s with the buffer armed

### 4K and high frame rates
`sentiment-capture-benchmark` records the main monitor at one size and frame rate after another, with the engine's own capture, encoders and replay buffer, and prints a table for this file. it is built with the tests and isn't in the release package

```
cmake --build --preset release
build\rundir\Release\bin\64bit\sentiment-capture-benchmark.exe
```

- exit Sentiment first: it does nothing while an engine runs (exit code 3), and no engine can start until it ends. the PC must be unlocked and its screen on: with the screen off everything captured is black, so it stops
- it covers the main monitor with slowly moving stripes, as a screen where nothing moves is hardly captured, and every run then captures the same. `--screen-as-is` leaves them out, to measure with a game. clicks on them do nothing
- `--pictures 1920x1080@60,3840x2160@120` and `--buffer-seconds 30` choose what is measured. the default takes about 6 minutes: up to 4K at 240 frames a second, with a 30 second buffer. hold Esc to stop
- it captures and plays no sound, reads no settings, and keeps its clips in a temporary folder it deletes
- each picture is measured in a process of its own, from 3 s after its start until the buffer is full. the bitrate is 8000 kbps for 1080p and grows with the number of pixels

| column | what it says |
|---|---|
| encoder | the encoder that was used. `obs_x264` is the processor's, used when the graphics card's didn't start |
| frames drawn too late | frames the graphics card was too busy to draw in time, which the clip shows twice instead |
| frames the encoder skipped | frames the encoder was too slow for |
| encoder load | how busy the video encoder was with this, as Task Manager shows it |
| CPU, memory | of the process, with a full buffer |
| saving a clip | from asking until the file is finished, the median of three |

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

## 4K and high frame rates (2026-12-27)
`sentiment-capture-benchmark` with its stripes on the 4K monitor at 160 Hz, and nothing else heavy running. the rows with two runs were measured again right after, and show both

| picture | frames drawn too late | frames the encoder skipped | encoder load | CPU (of one core) | memory | saving a clip | clip size |
|---|---|---|---|---|---|---|---|
| 1920x1080@60 | none | none | 56% | 11% | 259 MB | 188 ms | 29 MB |
| 1920x1080@120 (two runs) | none | none | 51%, 50% | 19%, 18% | 253 MB | 223, 215 ms | 29 MB |
| 1920x1080@240 | none | none | 82% | 42% | 258 MB | 269 ms | 29 MB |
| 2560x1440@120 | none | none | 69% | 20% | 335 MB | 233 ms | 52 MB |
| 3840x2160@60 | none | none | 71% | 13% | 565 MB | 260 ms | 118 MB |
| 3840x2160@120 (two runs) | none | none | 70%, 71% | 24%, 15% | 579 MB | 271, 273 ms | 118 MB |
| 3840x2160@160 | none | none | 88% | 20% | 592 MB | 297 ms | 118 MB |
| 3840x2160@240 (two runs) | none | 98.6% | 99.6% | 118%, 126% | 747 MB | failed | |

- all of them used the graphics card's encoder (`h264_texture_amf`)
- 4K at 240 frames a second is more than this encoder can do, and no clip could be saved. 4K at 160 works with little to spare
- the load doesn't grow evenly with the frame rate, so it can't be used to work out the limit of another picture
- a game, or other programs that use the graphics card or the processor, weren't part of this and leave less room. `--screen-as-is` measures with a game

## not measured yet
- from the clip hotkey to the file being written, which the benchmark above measures without the hotkey. saving writes already encoded video, so it should grow with the buffer's length
- 4K and high frame rates while a game runs

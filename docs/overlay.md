# overlay
`sentiment-overlay` is a small separate program that shows what the engine is doing in a corner of the screen, like the indicator of ShadowPlay or ReLive. it is a client of the engine like any other: it finds it through the discovery file, talks [the protocol](protocol.md), and the engine runs the same without it

```
build\rundir\Debug\bin\64bit\sentiment-overlay.exe [--corner top-left|top-right|bottom-left|bottom-right] [--monitor <number>] [--quiet]
```

## what it shows
- a dot: solid red while the replay buffer is armed (a clip can be saved), flashing red while a recording runs, solid light grey while neither (paused), and nothing while no engine is running
- "Saving clip..." beside the dot while a clip is being written
- a short notice beside the dot when a clip is saved (with its length), a recording is saved, or something fails (the buffer or a recording stopping by itself, a clip that couldn't be written). failures stay longer

`--quiet` draws the dot only while recording (notices still show). it sits on the monitor being recorded and moves when that changes (the primary one while the engine hasn't said, or if the recorded one is unplugged). `--monitor` keeps it on one monitor instead, counted from 0 in Windows's list

## how it behaves
- clicks and keys go to whatever is under it, and it never takes the focus or appears in the task bar or Alt+Tab
- it is excluded from screen capture, so it never appears in your clips or screenshots
- if it reaches an engine that refuses its requests (an older build), it says so in its console
- it starts before or after the engine, and reconnects if the engine restarts. one overlay runs per user; Ctrl+C stops it
- it can't draw over a game in exclusive full screen (that takes code inside the game, which anti-cheat tools object to). borderless-windowed games and normal programs work

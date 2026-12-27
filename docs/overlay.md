# overlay
`sentiment-overlay` is a small separate program that shows what the engine is doing in a corner of the screen, like the indicator of ShadowPlay or ReLive. it is a client of the engine like any other: it finds it through the discovery file, talks [the protocol](protocol.md), and the engine runs the same without it

```
build\rundir\Release\bin\64bit\sentiment-overlay.exe [--corner top-left|top-right|bottom-left|bottom-right] [--monitor <number>] [--quiet] [--start-animation off|border] [--capturable]
```

## what it shows
- a dot: solid red while the replay buffer is armed (a clip can be saved), flashing red while a recording runs, solid light grey while neither (paused), and nothing while no engine is running
- "Saving clip..." beside the dot while a clip is being written
- a short notice beside the dot when a clip is saved (with its length), a recording is saved, or something fails (the buffer or a recording stopping by itself, a clip that couldn't be written). failures stay longer

`--quiet` (the launcher's **Show dot only while recording**) draws the dot only while recording (notices still show). `--corner` (the launcher's **Overlay corner**) picks where it sits, top left by default. it sits on the monitor being recorded and moves when that changes (the primary one while the engine hasn't said, or if the recorded one is unplugged). `--monitor` keeps it on one monitor instead, counted from 0 in Windows's list

## in clips and recordings
the overlay is kept out of everything that captures the screen, so it never appears in your clips. with `--capturable` (the launcher's **Show overlay in recordings**) it is left in: the dot, the notices and the animations then show in clips, recordings and screenshots, and also in screen sharing, since Windows can't make it visible to Sentiment alone. it is also how to check the overlay's look with a screenshot

## start animation
off by default. with `--start-animation border` (the launcher's **Start animation** menu) a thin white line draws a border around the recorded monitor when the engine starts: from the top right corner leftwards and downwards, and from the bottom left corner upwards and rightwards, meeting after 0.8 s. the whole border stays for half a second, then is erased along the same paths. it plays once each time the overlay reaches an engine, also one that starts paused. pausing and resuming clipping don't play it, since the dot shows those

when the recorded display is switched while it is on, the border of the old monitor glides across to the new one (half a second, slowing at both ends) and stays there for a moment, then is erased into the corners the way the start animation is. an exit animation goes with it: when the engine goes away (a restart, or Exit) and when the launcher closes the overlay, a half-second version plays from the top left and bottom right corners, so the opposite way round. when the engine comes back the start animation follows, after the exit has finished. the overlay is asked to finish by the launcher through a named event (`Sentiment.Overlay.Stop`), so the exit can play; run by hand it still ends with Ctrl+C at once

animations must never cost anything when they are off: the engine is a separate process they can't touch, and the overlay creates no windows or timers for them until one plays. any slowdown is only while one plays, and is kept small; see [performance](development/performance.md#the-start-animation-2026-12-06).

the timings, the line width and colours and the glide's easing are constants in one marked block at the top of `src/overlay/border_animation.hpp`, so changing how an animation looks is a change there, with the timing tests updated to match.

like the indicator it lets clicks through and is left out of captures. it is four thin windows moved for about two seconds (half a second for the exit), and nothing runs between plays. while it plays, a borderless-windowed game on that monitor may be composed by Windows instead of shown directly, as with any window on top

## how it behaves
- clicks and keys go to whatever is under it, and it never takes the focus or appears in the task bar or Alt+Tab
- it is excluded from screen capture, so it never appears in your clips or screenshots
- if it reaches an engine that refuses its requests (an older build), it says so in its console
- it starts before or after the engine, and reconnects if the engine restarts. one overlay runs per user; Ctrl+C stops it
- it can't draw over a game in exclusive full screen (that takes code inside the game, which anti-cheat tools object to). borderless-windowed games and normal programs work

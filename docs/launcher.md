# launcher
`sentiment-launcher` runs the engine and the overlay for you, with an icon in the notification area instead of console windows. it is the program to start; the others still run on their own

```
build\rundir\Release\bin\64bit\sentiment-launcher.exe          start
build\rundir\Release\bin\64bit\sentiment-launcher.exe --quit   close the running one
```

it starts `sentiment-engine` and `sentiment-overlay` from its own folder, so the three have to stay together. one launcher runs per user

## the menu
click the icon (a dot): pause or resume clipping, save clip, start and stop recording, choose the display, desktop audio and microphone to record, open the clips folder, open the settings file, open the logs folder, pick the overlay's corner, show its dot only while recording, pick a start animation, show the overlay in recordings, restart the engine (it then reads its settings file; [a running one can too](configuration.md#changing-settings-while-the-engine-runs)), start at login, and Exit

Start at login is off until you turn it on. it is a per-user entry (no admin rights) that points at the launcher you turned it on from

pausing stops the replay buffer, which discards what it holds, so nothing from before you resume can be clipped. it doesn't stop a recording, and it isn't remembered: a restarted engine follows `auto_arm` again. the line is missing while there is no engine to ask

**Display** lists your monitors with a mark on the recorded one. choosing another switches at once and nothing is stopped: the buffered footage is kept and a recording carries on, so either may show both monitors in turn. the overlay moves with it, and the choice is saved for next time. the submenu is missing while there is no engine, or one that started with no monitor. if the chosen display isn't connected when the engine starts, the primary one is recorded and a notification says so

**Desktop audio** (the speakers or headphones whose sound is recorded) and **Microphone** each list **Windows default**, your devices and **Off**. a choice applies at once without stopping anything and is saved. **Windows default** follows the device you pick in Windows. if a chosen device isn't connected when the engine starts, the default is recorded and a notification says so. the submenus are missing while there is no engine

**Open clips folder** opens the `clip_directory` of the [settings file](configuration.md), creating it if no clip has been saved yet. the file is read each time, so after an edit it opens the new folder even though the engine saves there only once the change is applied

**Overlay corner** is where on the recorded monitor the overlay sits (top left unless you change it), and **Show dot only while recording** hides its dot the rest of the time; notices still show ([what the overlay shows](overlay.md#what-it-shows)). both are saved with the start animation in the file named below, and the overlay restarts to apply them

other programs may change that file while the launcher runs: the launcher notices, restarts the overlay with the new settings, and keeps them when you next choose something in the menu. replace the file in one step (write another and rename it) and leave the other keys as they are. a file that can't be read as json is ignored until it can

**Start animation** is **Off** or **Border lines** ([what it looks like](overlay.md#start-animation)). the choice is saved in `%LOCALAPPDATA%\Sentiment\launcher-config.json` (`launcher-config-dev.json` for dev builds), and the overlay restarts to apply it, which also plays it once. with it on, Exit and Restart engine play a short exit animation first

**Show overlay in recordings** is ticked when the overlay is left in clips, recordings and screenshots ([why you might](overlay.md#in-clips-and-recordings)). it is off by default and saved with the start animation in the same file, and the overlay restarts to apply it

## the icon
- red: clipping (the replay buffer is armed)
- flashing red: recording
- light grey: paused, neither clipping nor recording
- dark grey: the engine isn't there (starting, restarting or stopped)

## what it looks after
- a program that crashes is started again after 1, 2 and then 4 seconds. after three restarts without a minute of healthy running it gives up and shows a notification; Restart engine tries again
- an engine that can't use its settings file is not retried: the notification says so, and the engine's log names the problem
- a program that ends normally stays stopped, so `sentiment-ctl stop` or Ctrl+C isn't undone
- an engine that is already running is taken over, not duplicated. an overlay started by hand is left alone, and the launcher says it can't manage it
- Exit and `--quit` ask the engine to stop and wait for it, so a recording is finished properly; it is ended by force only after 30 seconds
- when you sign out or shut down, the launcher ends the overlay at once, without its exit animation, and asks the engine to stop first. Windows may not wait long enough, so stop a recording before signing out (this hasn't been verified)
- if the launcher itself crashes, the overlay closes with it but the engine keeps running, so a recording isn't cut off. starting the launcher again takes the engine over

what happens is written to `launcher-*.log` in the [logs folder](configuration.md#logs)

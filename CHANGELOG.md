# Changelog
what changed for users and client authors in each version. versions are `major.minor.patch`; before `1.0.0` the protocol and config may still change between minor versions. the protocol also has its own number, see [docs/protocol.md](docs/protocol.md#versioning)

## Unreleased

### Added
- `capture.set_target` captures one game or window in place of the monitor, so clips don't show the desktop or other windows. the monitor comes back when the game or window closes, and switching keeps the footage in the buffer. nothing is loaded into the game ([protocol](docs/protocol.md#captureset_target))
- standby: the engine records nothing and lets go of the screen, sound and microphone until there is something to capture, then arms the replay buffer again (`capture.set_target` with `{"kind": "standby"}`, `capture.target_changed`, `target` and `buffer_waiting` in `engine.status`)
- `output_size_follows_monitor`, off by default: clips and recordings have the size of the captured monitor, as far as encoders can, also after another monitor is chosen or its resolution changes ([configuration](docs/configuration.md#output-size-that-follows-the-monitor))
- settings can be changed without restarting the engine: `settings.apply` (`sentiment-ctl apply-settings`) reads the settings file again and uses what changed, and `settings.applied` tells every client. size, frame rate, clip length, audio tracks and encoders make the replay buffer start over, which drops its footage, and wait for a recording to end ([which settings](docs/configuration.md#changing-settings-while-the-engine-runs))
- the engine tells when the video encoder is too slow for the size and frame rate, which can keep clips from being saved: `encoder.behind`, `encoder_behind` in `engine.status`, and `encoder_behind` as the reason of `clip.save_failed` ([protocol](docs/protocol.md#encoderbehind))
- `clip.list`, which lists the clips in the clip folder with their path, length and date (`sentiment-ctl clips`)
- the overlay's corner, and showing its dot only while recording, can be set from the tray (**Overlay corner**, **Show dot only while recording**); before, only `sentiment-overlay --corner` and `--quiet` did it
- **Open clips folder** in the tray menu
- the running launcher applies overlay settings that another program saves in `launcher-config.json`
- `app_audio_tracks`, empty by default: up to three programs, by file name (`["Discord.exe"]`), whose sound gets an audio track of its own, after desktop audio and microphone, and isn't in the desktop audio ([configuration](docs/configuration.md#programs-with-an-audio-track-of-their-own))
- a `separate_audio_tracks` setting; set it to `false` for one track with desktop audio and microphone mixed
- optional noise reduction for the microphone (`microphone_noise_reduction`), off by default
- an optional sound when a clip is saved (`save_sound`: `chime`, `pop`, `bell` or `shutter`), off by default. it is kept out of clips; while it is on, the default desktop audio records every output device, not only the default one

### Changed
- the start animation plays only when the engine starts, also if it starts paused, and no longer each time clipping resumes
- clips are named after the game or app being recorded and the time, like `Elden-Ring__2026-12-23__14-05-09.mp4` (`Desktop__...` when there is none), instead of only the time. recordings keep their names
- arming the buffer and starting a recording no longer hold up other clients' commands. a client that sends more commands before a start's reply may get their replies first ([protocol](docs/protocol.md#messages))
- `engine.shutdown` (and `sentiment-ctl stop`) is refused with `10001` while a recording is starting or running, and waits for a clip being saved, whose event still reaches the clients
- clips and recordings have desktop audio and microphone as two audio tracks, so each can be turned up, down or off afterwards. many players and sites play only the first track, desktop audio

### Fixed
- a setting the engine doesn't know, such as one from a newer version, no longer stops it from starting. it is ignored and named in the log
- clips could be up to 2 seconds shorter than `buffer_length_seconds`. once the buffer is full they are now at least that long, and up to about 2 seconds longer
- clips and recordings of a monitor in HDR were black apart from the mouse cursor. they now look as they do on the screen, whichever monitor it is, and HDR can be turned on or off while clipping
- a recording started while the replay buffer was armed missed up to its first 2 seconds, and a very short one could have no video. fixed for AMD and NVIDIA encoders; with Intel's and the software one the start can still be missing
- stopping the replay buffer took 10 seconds and ended as `timed_out` while the video encoder was too slow for the size and frame rate. it now stops at once, unless a clip is still being saved
- a clip was reported as failed after 10 seconds when the video encoder was further behind than that, as on a PC that is busy with other programs. it is now waited for, up to a minute after the hotkey, and `clip.saved` comes late
- the clip hotkey did nothing while some games had the focus: a game can turn registered hotkeys off. the engine now also reads the keyboard's raw input; it only looks for the hotkey, and keeps or logs nothing else

## 0.3.0 - 2026-12-07
overlay animations, audio device menus and a downloadable zip. protocol version still 1

### Added
- a release zip with everything needed (FFmpeg, the Visual C++ runtime and all license texts), a symbols zip and a sources zip with the complete corresponding source; unzip and run `bin\64bit\sentiment-launcher.exe`
- the overlay shows "Saving clip..." as soon as a clip is asked for (`clip.saving` event)
- an optional start animation: lines drawn around the recorded monitor when clipping starts (tray **Start animation**, or `sentiment-overlay --start-animation border`); off by default; it also plays a short exit animation when Sentiment closes or the engine restarts, and the border glides to the new monitor when the recorded display is switched
- an option to show the overlay in clips, recordings and screenshots, instead of hiding it from them (tray **Show overlay in recordings**, or `sentiment-overlay --capturable`)
- the desktop audio and microphone devices can be chosen from the tray, or turned off, without stopping anything (`audio.list`, `audio.select`, `audio.changed`, new `engine.status` fields and a `desktop_audio_device_id` setting)

### Changed
- the launcher and overlay notice a starting or restarted engine sooner, about half a second at startup

### Known limitations
- Windows only (64-bit); the programs are not signed, so Windows shows a SmartScreen warning on first run
- config changes other than the recorded display and audio devices take effect when the engine restarts
- unplugging the recorded monitor while running should leave a black picture until it is back; a chosen monitor missing at startup is only looked for again at the next start
- signing out or shutting down while recording is not verified and may cut the file off: stop the recording first; no exit animation plays at sign-out
- not yet tried by hand: the notification for a missing display, opening the settings and logs from the tray, and start at login
- the overlay doesn't show over exclusive full screen games

## 0.2.0 - 2026-12-05
a tray launcher and display switching. protocol version still 1

### Added
- `sentiment-ctl watch`, which prints the engine's events
- the captured monitor can be changed while running (`monitor.list`, `monitor.select`, `monitor.changed`), and a `monitor_id` setting remembers it (the primary monitor stands in if it is missing at startup)
- `engine.status` reports the captured monitor (`monitor`, `monitor_stand_in`)
- the engine logs its version and the video encoder it uses
- `sentiment-launcher`: runs the engine and overlay with a tray icon and menu (the icon shows clipping, recording or paused, clipping can be paused and the recorded display chosen), restarts them after a crash, and can start at login
- log files for the engine and overlay in `%LOCALAPPDATA%\Sentiment\logs`

### Changed
- the overlay sits on the monitor being recorded instead of the primary one
- the overlay's dot is solid red while clipping, flashes only while recording and is light grey while paused (it used to flash for both, and show nothing while paused)
- the engine and overlay exit with code 3 when another copy is already running, and the engine with code 4 when its settings file can't be used
- all programs are built into one folder, `build\rundir\<config>\bin\64bit`

### Fixed
- a possible crash when the engine failed partway through starting, for example if it couldn't write its discovery file
- starting a recording while the last one was stopping could wait forever if closing it got stuck
- starting a recording or the buffer right after a slow stop could fail without waiting for the old output to close
- the engine failing to start when a folder name has characters outside the Windows code page
- connection errors from `sentiment-ctl` showing source file paths and function names

### Known limitations
- Windows only, and only built from source (no packages yet), with Visual Studio 2026
- config changes other than the recorded display take effect when the engine restarts
- unplugging the recorded monitor while running should leave a black picture until it is back; a chosen monitor missing at startup is only looked for again at the next start
- signing out or shutting down while recording is not verified and may cut the file off: stop the recording first
- not yet tried by hand: that the chosen display is kept across a restart, the notification for a missing display, opening the settings and logs from the tray, and start at login
- the overlay doesn't show over exclusive full screen games
- arming and starting a recording hold up other clients' commands while the encoders start
- `engine.shutdown` doesn't yet refuse while recording

## 0.1.0 - 2026-12-03
first version: headless clipping on Windows, protocol version 1

### Added
- capture of one monitor with desktop audio and microphone, using libobs 33.0.3
- replay buffer that saves the last 30 seconds (1 to 600) as an MP4, and normal recordings
- global clip hotkey (Ctrl+Alt+F10 by default), working without any client
- hardware H.264 encoding (NVIDIA, AMD, Intel) with x264 as the fallback, and a setting to turn vendors off
- output size and frame rate settings; the monitor is scaled to fit, keeping its shape
- black video when no monitor can be captured, optionally keeping only the audio as M4A
- JSON config file, created with the defaults on the first run
- JSON-RPC 2.0 control over a local websocket with token authentication and a discovery file, with commands for status, the buffer, recordings and shutdown, and events for what happens
- `sentiment-ctl`, a command-line client
- `sentiment-overlay`, an on-screen indicator that is click-through and left out of captures

### Known limitations
- Windows only, and only built from source (no packages yet)
- the engine and overlay are started by hand, from different build folders, and print to their consoles; there is no log file
- config changes take effect when the engine restarts
- the overlay doesn't show over exclusive full screen games, and armed and recording look the same
- arming and starting a recording hold up other clients' commands while the encoders start
- `engine.shutdown` doesn't yet refuse while recording

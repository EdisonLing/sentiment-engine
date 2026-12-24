# the libobs engine
`obs::ObsEngine` (`src/obs/`) implements `core::Engine` on libobs. it holds the rules (who may start, stop or save, and when to give up); the outputs it drives do the libobs work

## pieces
- `ObsContext`: starts libobs once per process and shuts it down in the order libobs needs. a second context in the same process is refused
- `CapturePipeline`: the monitor and audio sources and the shared encoders, created once and used by every output, so the screen is captured and encoded once however many outputs run. the video encoder is the first of nvenc, amd, quick sync and x264 that starts; vendors can be disabled in the settings. a mutex serializes giving encoders to an output and replacing the video encoder after a failed start
- a file can only begin at a keyframe, and the shared encoder makes one every 2 seconds. so each output start asks the encoder for one right away (`EncoderSet::request_keyframe`), or a recording started while the buffer runs would miss its first moments. libobs can only be asked by applying the encoder's settings again, which works for amd and nvenc; with quick sync and x264 the gap remains
- `CaptureSources` also lists the monitors and switches the captured one while outputs run (the `MonitorCapture` interface in `output.hpp`). `choose_monitor` picks it at startup: the saved `monitor_id`, else the primary one standing in, or `monitor_index` while no id is saved. it does the same for the two audio devices (the `AudioCapture` interface, `choose_audio_device`)
- outputs: `LibobsReplayOutput` (libobs `replay_buffer`) and `LibobsRecordingOutput` (libobs `mp4_output`, a hybrid MP4 that survives a crash), both built on `LibobsOutputHandle`. `ObsEngine` only sees the `Output` interface in `output.hpp`, created through factories, so the same rules are tested with stand-in outputs on any machine
- `OutputLifecycle` and `ClipSaveLifecycle`: the state machines (stopped, starting, active, stopping) and the save in progress, with the deadline of their watchdogs. pure logic, no threads
- `EventThread`: one thread that runs listener callbacks and watchdog timers in order. libobs calls our signal handlers while holding its own locks, so a handler only records what happened and posts it here; everything that takes the engine's locks or calls libobs again runs on this thread
- `FileFinisher`: one thread for the file work after a clip or recording is finished: reading a clip's length, and taking the audio out of the file when the video is black (`extract_audio`, a stream copy of the first audio track into an M4A with FFmpeg's libavformat, written to a partial file and read back before it takes its name)
- `OutputReaper`: one thread that destroys outputs. destroying a libobs output joins its muxer thread and can take long, so it never runs on the event thread, where it would hold up every timer and event

## rules
- the replay buffer and a recording are independent: either can run alone or both at once, each with its own state, and a clip can be saved while recording
- a start may block while encoders start, with no lock held. a second start of the same output is refused meanwhile
- a successful start is announced (`on_buffer_armed`, `on_recording_started`) on the event thread, which keeps it ahead of the events of a stop that follows right away; a failed start announces nothing
- a failed start steps down to the next video encoder and retries, but only while the other output is idle: the encoders are shared, and replacing one under a running output is unsafe
- a stop is a request that ends with libobs's stop signal. if it hasn't ended after the stop timeout, the engine reports the stop as `timed_out` and lets go of the output; a late signal of that run is ignored (every run has a generation number)
- a recording stop is reported after its output is destroyed, which is when the file is closed. if libobs hasn't finished destroying it by the destroy timeout, the stop is reported as `timed_out` instead (the file may be incomplete). a buffer stop is reported before the destroy, so a slow destroy doesn't hold it up
- starting an output waits until the old one has been destroyed, and fails with `start_failed` if that takes longer than the destroy timeout
- a clip save ends with libobs's saved signal, or fails as `write_failed` when the output is destroyed first, or as `timed_out` at the save timeout. libobs finishes a clip while destroying the output, so a disarm during a save still delivers the clip
- a clip is named after the app seen on the captured monitor at the moment of the save (`platform::visible_app_name`, which is asked before the engine's lock is taken), through the name format `clip_name_format` makes for libobs. if the app can't be told the clip is saved as a `Desktop` one. recordings are named after the time only
- listing clips (`list_clips`) reads the clip folder every time and keeps no index, so files that were deleted, renamed or copied in by hand are always right. only the clips of the page asked for are opened
- the clip's duration is read from the file's movie header (`read_mp4_duration`), as libobs doesn't report it
- with no monitor to capture (`missing_video` black_video) and `black_video_files` set to `extract_audio`, a finished clip or recording is replaced by an M4A of its audio, and that file is reported. the MP4 is deleted only after the M4A is complete; if the extraction fails the MP4 is kept and reported. a recording that was reported `timed_out` is never extracted, as its file may still be open
- the destructor stops both outputs, waits for them to be destroyed and reports every accepted save before it returns. it can't give up on a destroy that hangs, as the output still uses the pipeline that the engine's owner frees next

## workarounds
libobs problems we work around are marked `XXX(<name>)` in the source (`grep -rn XXX src tests`): one libobs start per process, the win-capture hook thread that can be joined only once, the shutdown order of libobs's graphics and destruction queues, and `mp4_output` signalling stop before it closes its file

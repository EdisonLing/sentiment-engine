# Engine protocol
how a client finds, connects to and talks to a running sentiment-engine. every change to a command or event updates this file in the same commit

### Finding the engine
the engine listens on `127.0.0.1` on a port the OS picks, and writes a per-user discovery file while it runs:

- `%LOCALAPPDATA%\Sentiment\engine.json` (release), `engine-dev.json` (dev builds)

```json
{"port": 54321, "token": "<64 hex characters>", "pid": 4242, "protocol": 1}
```

| Field | Meaning |
|---|---|
| `port` | websocket port on `127.0.0.1` |
| `token` | secret for the handshake, new on every engine start |
| `pid` | engine process id; if no such process runs, the file is stale (engine crashed) |
| `protocol` | protocol version, see [Versioning](#versioning) |

the file is removed on clean shutdown and replaced atomically, so it's never half written. read it quickly and close it (or open with delete sharing), since the engine can't replace it while it's held open

### Connecting
websocket handshake to `ws://127.0.0.1:<port>/` with the header `Authorization: Bearer <token>`

| Status | Why |
|---|---|
| `101` | accepted |
| `400` | not a websocket upgrade |
| `401` | missing or wrong token |
| `403` | has an `Origin` header; browsers always send one and web pages may never reach the engine, so clients must not send it |

handshake must arrive within 30 s and be under 8 KiB

### Messages
[JSON-RPC 2.0](https://www.jsonrpc.org/specification) over websocket text frames, one message per frame. a client's message is at most 64 KiB; a reply can be larger (`clip.list`). binary frames close the connection (code 1003)

```json
→ {"jsonrpc": "2.0", "id": 1, "method": "engine.ping"}
← {"jsonrpc": "2.0", "id": 1, "result": "pong"}
← {"jsonrpc": "2.0", "id": 2, "error": {"code": -32601, "message": "method not found"}}
```

- `id` is a string, number or null and comes back unchanged; use it to match responses to requests, since events can arrive in between
- replies can arrive in a different order than their requests (a slow command answers after a quick one sent later); match them by `id`
- a request without `id` is a notification: it runs but never gets a reply, not even an error
- `params` is optional, and an object or array when present
- starting an output (`buffer.arm`, `recording.start`), changing what is captured (`monitor.select`, `capture.set_target`) and `settings.apply` can take a moment, and other commands are answered meanwhile, also ones sent later on the same connection: match replies by `id`, and wait for a start's reply before sending a command that depends on it. these run one at a time, in the order they arrive
- batch requests (arrays) are not supported and get an invalid request error
- methods are named `area.action` (`engine.ping`), events `area.past_tense` (`clip.saved`)

### Errors
| Code | Meaning |
|---|---|
| `-32700` | parse error: not valid JSON |
| `-32600` | invalid request: not a JSON-RPC 2.0 request, or a batch |
| `-32601` | method not found |
| `-32602` | invalid params |
| `-32603` | internal error: the command failed unexpectedly (details stay in the engine log) |

-32768 to -32000 is reserved by JSON-RPC. engine-specific errors start at 10000, clear of HTTP statuses (100-599) and websocket close codes (1000-4999), in blocks of 1000 per method area: `engine.*` uses 10000-10999, the next area 11000-11999, and so on

| Code | Meaning |
|---|---|
| `10001` | busy: a recording is running, which `engine.shutdown` won't cut off, or the engine is already shutting down and starts nothing new |

### Versioning
`protocol` in the discovery file changes whenever a change would break existing clients (a command removed or renamed, a param or result changed incompatibly). adding commands, events, optional params or result fields doesn't change it

never changes, so any client can always stop or identify any engine: the discovery file, the handshake, the message format, `engine.ping` and `engine.shutdown`

version 1 is the first published protocol

---

## Commands

### `engine.ping`
health check; answers without touching capture

- params: none
- result: `"pong"`

### `engine.shutdown`
stops the engine gracefully: the reply is sent first, then every client is closed with code 1001 (going away), the discovery file is removed and the process exits. clients that don't answer the close within 5 s are dropped

a clip being saved is finished first, and its `clip.saved` or `clip.save_failed` sent, so the close can come up to 10 s after the reply. a clip that takes longer than that, as the video encoder is far behind, is lost. until then `buffer.arm`, `buffer.save`, `recording.start`, `monitor.select`, `capture.set_target` and `settings.apply` are refused with `10001`

while a recording is starting or running the engine refuses. a client that wants it gone sends `recording.stop` and asks again after `recording.stopped`. asking again sooner is accepted too: the engine closes the file before it exits, but the client is gone before `recording.stopped`

- params: none
- result: `null`
- errors: `10001`

### `engine.status`
what the engine is doing right now

- params: none
- result: `{"buffer": "active", "recording": "stopped", "saving_clip": false, "monitor": "\\\\?\\DISPLAY#...", "monitor_stand_in": false, "desktop_audio": "default", "microphone": "", "desktop_audio_stand_in": false, "microphone_stand_in": false, "target": null, "buffer_waiting": false, "encoder_behind": false, "encoder_behind_cause": null}`; `buffer` and `recording` are `"stopped"`, `"active"` or `"stopping"`. `monitor` is the id of the monitor being captured (see `monitor.list`), or `null` when none is. `monitor_stand_in` is `true` when the chosen monitor wasn't connected at startup and the primary one is captured instead, until a monitor is selected. `target` is what is captured in place of the monitor: a game or window as `{"kind": "game", "name": "Hades II", "pid": 12345, "window": "1311790"}`, `{"kind": "standby"}`, or `null` for the monitor (see `capture.set_target`). `buffer_waiting` is `true` in standby if the replay buffer is armed when that ends. `encoder_behind` is `true` while the video encoder is behind, and `encoder_behind_cause` says why, or is `null` (see `encoder.behind`)

### `monitor.list`
the monitors that can be captured

- params: none
- result: `[{"id": "\\\\?\\DISPLAY#...", "name": "DELL G2723H", "width": 1920, "height": 1080, "primary": false, "captured": true}]`. `id` is the monitor's Windows device interface path, which stays the same when others are plugged in or out; `name` may be empty; the size is in real pixels

### `monitor.select`
captures another monitor from now on, without stopping anything: the buffer keeps its footage and a recording carries on, so either may show the old monitor and then the new one. the picture follows a frame or two later, scaled to fit the output size. only if the output size follows the monitor ([configuration](configuration.md#output-size-that-follows-the-monitor)) and the new one has another size does the buffer start over right after, with `buffer.stopped`, `buffer.armed` and `settings.applied`. the choice is also saved to the settings file for the next start

- params: `{"id": "\\\\?\\DISPLAY#..."}`
- result: `{"saved": true}`, or `{"saved": false, "problem": "..."}` if the switch happened but the settings file couldn't be changed. selecting the monitor already chosen changes nothing and sends no event, except in standby, which any selection ends
- errors: `10001`, `11003` (after standby, see `capture.set_target`; the choice isn't saved then), `13001`, `13002`

if the captured monitor is unplugged while the engine runs, the picture is black until it is back. if the chosen one is missing when the engine starts, the primary one is captured instead (see `engine.status`)

### `capture.set_target`
captures one program's window in place of the monitor, or the monitor again, without stopping anything: the buffer keeps its footage and a recording carries on, so either may show what was captured before and then the target. the window is scaled to fit the output size, with bars where the shapes differ, and is captured even while other windows cover it. the sound doesn't change. every client can set the target, and the last one set counts. it isn't saved for the next start, but it stays when the client that set it disconnects

- params: `{"target": {...}}` or `{"target": null}`, where `target` is one of
  - `{"kind": "game", "name": "Elden Ring", "pid": 12345, "window": "197846"}`: this window, and the windows its program opens after it, until the program ends
  - `{"kind": "window", "name": "Notepad", "pid": 12345, "window": "197846"}`: this window until it closes
  - `{"kind": "screen", "monitor": "\\\\?\\DISPLAY#..."}`: a monitor, as `monitor.select` does, but without saving the choice
  - `{"kind": "standby"}`: nothing is recorded until there is something to capture, see below
  - `null`: the chosen monitor
- `pid` is the process id and `window` the window's handle (`HWND`) as a decimal number in a string, since it may not fit a JSON number. `name` is what clips are named after; without it they are named as usual. other fields are ignored
- result: `null`. setting the same target again changes nothing
- errors: `10001`, `13001`, `13002`, `16001`: what was captured before goes on then. `11003`: the target is captured, but the buffer that standby stopped couldn't be armed again

when the program ends or the window closes, the chosen monitor is captured again, without an event. `monitor.select` during a target changes the monitor that comes back, not the target

what is seen of the desktop:
- until the window's first picture arrives, a moment after the command, the monitor is still shown
- while the window is minimized the picture is black
- if a window can't be captured, or its picture stays away for 2 seconds although it is open, the monitor is shown until there is one
- a program in exclusive full screen has its whole monitor captured, as Windows may not give out its window. for a moment after it leaves full screen (up to 0.1 s) the desktop can be seen

in standby:
- no picture, desktop audio or microphone is captured, and the devices are let go. the replay buffer is stopped and its footage dropped, once a clip being saved is finished. a recording is stopped and its file kept. the reply comes when both have stopped
- any other target ends it, `null` too, and so does `monitor.select`. the buffer is then armed again if it was before, so don't send `buffer.arm`. a target that is refused leaves the engine in standby
- `buffer.save` and `recording.start` are refused with `16003`. `buffer.arm` and `buffer.disarm` succeed and only decide whether the buffer is armed afterwards (`buffer_waiting` in `engine.status`), without an event
- `capture.target_changed` tells that it began, with `buffer.stopped` and `recording.stopped` (reason `requested`) if they ran. when it ends come `capture.target_changed` and then `buffer.armed`

### `audio.list`
the devices of one kind of audio that can be captured

- params: `{"kind": "desktop"}` or `{"kind": "microphone"}`; `desktop` devices are speakers and headphones, whose sound is recorded
- result: `[{"id": "{0.0.0.00000000}.{...}", "name": "Speakers (Realtek Audio)", "default": true, "captured": false}]`. `id` is the Windows endpoint id; `default` marks Windows's default device, `captured` the one chosen by its id

`engine.status` says what is chosen, in `desktop_audio` and `microphone`: a device's id, `"default"` (follow Windows's default) or `""` (not captured). `desktop_audio_stand_in` and `microphone_stand_in` are true while the default stands in for a chosen device that was missing when the engine started

### `audio.select`
captures another device from now on, without stopping anything, and remembers it for the next start

- params: `{"kind": "microphone", "id": "<an id from audio.list, \"default\" or \"\">"}`
- result: `{"saved": true}`, or `{"saved": false, "problem": "..."}` if the switch happened but the settings file couldn't be changed. selecting what is already chosen changes nothing and sends no event
- errors: `14001`, `14002`

### `buffer.arm`
starts the replay buffer. the reply comes once the encoders have started, which can take a moment

- params: none
- result: `null`
- errors: `10001`, `11001`, `11003`

### `buffer.disarm`
stops the replay buffer, ending with `buffer.stopped`

- params: none
- result: `null`
- errors: `11002`

### `buffer.save`
saves the buffered footage as a clip, sending `clip.saving` and ending with `clip.saved` or `clip.save_failed`

the file is named `<app>__<yyyy-MM-dd>__<HH-mm-ss>.mp4`, e.g. `Elden-Ring__2026-12-23__14-05-09.mp4`, in local time. `<app>` is the program seen on the captured monitor when the save was asked for (the one in use, else the one on top), with hyphens for spaces and without what a file name can't hold, or `Desktop` when there is none or the PC is locked. while `capture.set_target` captures a game or window, it is the target's name instead. it never contains `__`. treat the name as a label: the path in `clip.saved` is what identifies the clip

the clip ends at the moment of the request, but it can only be written once the video encoder has got there. that can take up to a minute when the encoder is behind (see `encoder.behind`), and other saves are refused with `11004` until then

- params: none
- result: `null`
- errors: `10001`, `11002`, `11004`, `16003`

### `clip.list`
the clips in the clip folder, newest first. it lists the `.mp4` and `.m4a` files that are there now, whoever put them there, but not those in subfolders or recordings

- params: optional `{"limit": 100, "offset": 0}`: how many clips to return (1 to 500, 100 if left out) after leaving out the first `offset`
- result: `{"clips": [{"path": "C:\\Videos\\Elden-Ring__2026-12-23__14-05-09.mp4", "duration_ms": 30000, "date": "2026-12-23T22:05:09Z"}], "total": 42}`. `duration_ms` is read from the file (0 if it can't be read, as while the clip is still being saved). `date` is when the file was last written, in UTC. `total` counts every clip in the folder, for asking for the next page; a clip saved between two pages moves the rest down by one
- errors: `-32602` for a number out of range

it reads files, so like a start it can take a moment while other commands are answered; it waits for a start that is running

### `recording.start`
starts a recording. the reply comes once the encoders have started, which can take a moment

- params: none
- result: `{"path": "C:\\Videos\\recording.mp4"}`, the file being written
- errors: `10001`, `12001`, `12003`, `16003`

### `recording.stop`
stops the recording, ending with `recording.stopped` once the file is closed

- params: none
- result: `null`
- errors: `12002`

### `settings.apply`
reads the settings file again and uses what changed, without a restart. write the file first ([configuration](configuration.md)), then send this. several changes are best sent as one, as some make the replay buffer start over

- params: none
- result: `{"applied": ["fps"], "waiting": [], "needs_restart": [], "problems": [], "buffer_restarted": true}`, where settings go by their keys in the file:
  - `applied`: in use now
  - `waiting`: need the replay buffer to start over, and are used once the recording that is running has ended
  - `needs_restart`: only read when the engine starts. listed every time until then
  - `problems`: `[{"key": "save_clip_hotkey", "problem": "..."}]`, couldn't be used, with a message safe to show the user; what was in use before stays in use, and it is tried again the next time. `key` is `null` when the settings are in use but the replay buffer couldn't be armed again
  - `buffer_restarted`: the replay buffer started over, so **the footage it had is gone**. a clip that was being saved is finished first
- errors: `10001`, `15001` (nothing changed then)

[configuration](configuration.md#changing-settings-while-the-engine-runs) lists which settings are used at once and which make the buffer start over. those that do can take a second, and `buffer.stopped` and `buffer.armed` are sent as if a client had asked for it. a buffer that was off stays off

### Engine errors
| Code | Meaning |
|---|---|
| `11001` | the replay buffer is already armed |
| `11002` | the replay buffer isn't armed (or is already stopping) |
| `11003` | the replay buffer failed to start; the message says why |
| `11004` | a clip save is already running |
| `12001` | a recording is already running |
| `12002` | no recording is running (or it is already stopping) |
| `12003` | the recording failed to start; the message says why |
| `13001` | there is no such monitor to capture |
| `13002` | what is captured can't be changed, because the engine started with no monitor to capture |
| `14001` | there is no such audio device |
| `14002` | what is captured can't be changed, because the engine has no audio capture |
| `15001` | the settings file can't be used; the message names the file and what is wrong |
| `16001` | the window to capture is closed, or its program has ended |
| `16003` | the engine is in standby, so there is nothing to save or record |

`11003` and `12003` carry a message safe to show the user (e.g. the encoder isn't available)

### Behavior
- `buffer.disarm`, `buffer.save` and `recording.stop` reply as soon as the request is accepted; the outcome arrives later as an event. every accepted request ends in exactly one event, even if capture stalls
- a clip ends at the moment `buffer.save` arrives
- disarming never loses a clip that is being written: a save in progress still finishes and sends `clip.saved`. a save the disarm reached before the backend started writing it ends with `clip.save_failed` (`write_failed`), and no file exists
- arming or starting while a stop is still finishing waits for it instead of failing
- a command's reply always arrives before any event it causes (e.g. `recording.start`'s reply before a `recording.stopped` from a failure right after starting)

## Events
JSON-RPC notifications (no `id`) sent to every connected client, whether or not it asked for the thing that happened: `{"jsonrpc": "2.0", "method": "clip.saved", "params": {...}}`. a client sees only events from after it connected, so it should call `engine.status` first; the start events (`buffer.armed`, `recording.started`) and the stop events then keep its picture of the engine current

### `buffer.armed`
the replay buffer started, after `buffer.arm` (or the engine's own start-up) succeeded. it comes after that command's reply

- params: `{}`

### `recording.started`
a recording started, after `recording.start` succeeded and its reply was sent

- params: `{"path": "C:\\Videos\\recording.mp4"}`, the file being written

### `monitor.changed`
another monitor is captured from now on, after `monitor.select`. the id is the same as before when that ended standby

- params: `{"id": "\\\\?\\DISPLAY#..."}`

### `capture.target_changed`
standby began or ended. other changes of the target aren't told, as when a game closes

- params: `{"target": {"kind": "standby"}}`, or the target that ended it, as in `engine.status`

### `audio.changed`
another audio device is captured from now on, after `audio.select`

- params: `{"kind": "microphone", "id": "default"}`

### `encoder.behind`
the video encoder is behind, or keeps up again. clips and recordings are uneven meanwhile, and a clip comes late or may fail to save (`encoder_behind` in `clip.save_failed`)

sent once when it begins, after the encoder has been at least 2 seconds behind for about 10 seconds in a row, so not for a short spike. sent again if the cause changes from `pc_busy` to `settings_too_high` meanwhile, and once more when it ends, after about 10 seconds less far behind, or when the replay buffer and the recording have stopped

- params: `{"behind": true, "cause": "pc_busy"}`, or `{"behind": false}`. `cause` is one of `settings_too_high` (the size and frame rate are too much for the encoder, so a smaller size or a lower frame rate helps) and `pc_busy` (other programs keep the PC busy: many frames were drawn late, and the encoder doesn't get its turn). older engines don't send it

### `settings.applied`
settings that changed in the settings file were applied: after `settings.apply` from any client, when a recording that settings waited for has ended, and when the output size followed the monitor to another size (`applied` is then `["output_size_follows_monitor"]`). not sent when nothing changed

- params: the same fields as the result of `settings.apply`

### `buffer.stopped`
the replay buffer stopped, after `buffer.disarm`, for changed settings (`buffer.armed` follows) or on its own

- params: `{"reason": "requested"}`

`reason` is one of `requested`, `bad_path` (output folder missing or not writable), `disk_full`, `encoder_failed`, `unsupported` (format or encoder not supported on this machine), `timed_out` (a requested stop never finished, so a recording file may not be complete), `unknown`

### `clip.saving`
a clip save was accepted, from `buffer.save` or the engine's own hotkey; `clip.saved` or `clip.save_failed` follows

- params: `{}`

### `clip.saved`
a clip from `buffer.save` was written

- params: `{"path": "C:\\Videos\\Elden-Ring__2026-12-23__14-05-09.mp4", "duration_ms": 30000}`; `duration_ms` is the clip's length, read from the file (0 if it can't be read). `path` ends in `.m4a` instead of `.mp4` when the engine has no monitor to capture and is set to extract the audio (`black_video_files`)

### `clip.save_failed`
a clip from `buffer.save` couldn't be written; no file exists then, but after `timed_out` or `encoder_behind` one may still appear, which no event tells

- params: `{"reason": "write_failed"}`, one of `write_failed` (the file couldn't be written, or a disarm cut the save off; libobs only logs why, so a full disk isn't reported separately), `timed_out` (it took too long), `encoder_behind` (it took too long because the video encoder is behind; `cause` then says why, as in `encoder.behind`)

### `recording.stopped`
a recording stopped and its file is closed, after `recording.stop` or on its own. the file is complete when `reason` is `requested`; on a failure it may be partial or missing

- params: `{"path": "C:\\Videos\\recording.mp4", "duration_ms": 120000, "reason": "requested"}`, `reason` as in `buffer.stopped`. `path` is the file `recording.start` returned, except that it ends in `.m4a` instead of `.mp4` when the engine has no monitor to capture and is set to extract the audio (`black_video_files`), and that file replaces the MP4

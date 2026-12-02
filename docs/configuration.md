# configuration
the engine reads one json file when it starts, so a change takes effect the next time it starts

- file: `%LOCALAPPDATA%\Sentiment\engine-config.json` (`engine-config-dev.json` for dev builds)
- first run: if the file doesn't exist the engine creates it with the defaults below, so there is a file to edit
- a key you leave out keeps its default. a key the engine doesn't know, a value of the wrong type or out of range, or a folder that isn't an absolute path stops the engine from starting, with a message that names the file and the key (a typo would otherwise be ignored without a trace)
- write backslashes in paths twice (`"C:\\Videos\\Clips"`), as json requires

| key | default | meaning |
|---|---|---|
| `clip_directory` | `<Videos>\Sentiment\Clips` | where saved clips go (created when the first one is saved) |
| `recordings_directory` | `<Videos>\Sentiment\Recordings` | where recordings go (created when the first one starts) |
| `buffer_length_seconds` | `30` | how much footage the replay buffer keeps, so how long a clip can be (1 to 600). it is held in memory |
| `video_bitrate_kbps` | `8000` | video bitrate |
| `audio_bitrate_kbps` | `160` | audio bitrate |
| `monitor_index` | `0` | which monitor to capture, counted from 0 in libobs's list |
| `microphone_device_id` | `"default"` | the microphone's WASAPI device id, `"default"` for the default one, `""` for no microphone |
| `missing_video` | `"fail"` | what to do when the monitor can't be captured: `"fail"` refuses to start, `"black_video"` records black frames with the audio |
| `black_video_files` | `"keep"` | with black video: `"keep"` leaves the MP4 as it is, `"extract_audio"` replaces each clip and recording with an `.m4a` of its audio |
| `disabled_encoder_vendors` | `[]` | hardware encoders never to use, from `"nvidia"`, `"amd"`, `"intel"`, for a PC where one keeps failing. software encoding is the fallback and can't be turned off |
| `auto_arm` | `true` | arm the replay buffer as soon as the engine starts |
| `save_clip_hotkey` | `"ctrl+alt+f10"` | the key combination that saves a clip, from anywhere. one or more of `ctrl`, `alt`, `shift`, `win` plus one key (a letter, a digit, `f1` to `f24`, or `space`, `enter`, `tab`, `escape`, `insert`, `delete`, `home`, `end`, `pageup`, `pagedown`, `up`, `down`, `left`, `right`, `printscreen`), joined by `+`. a modifier is required. if another program already uses the combination the engine says so at startup and keeps running without the hotkey |

`<Videos>` is the user's videos folder.

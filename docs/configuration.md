# configuration
the engine reads one json file when it starts, and again when a client asks it to ([changing settings while the engine runs](#changing-settings-while-the-engine-runs))

- file: `%LOCALAPPDATA%\Sentiment\engine-config.json` (`engine-config-dev.json` for dev builds)
- first run: if the file doesn't exist the engine creates it with the defaults below, so there is a file to edit
- a key you leave out keeps its default. a value of the wrong type or out of range, or a folder that isn't an absolute path stops the engine from starting (exit code 4), with a message that names the file and the key
- a key the engine doesn't know is ignored and left in the file, so settings from a newer version don't stop an older one. the engine's log names each one, which also helps to find a typo
- write backslashes in paths twice (`"C:\\Videos\\Clips"`), as json requires

| key | default | meaning |
|---|---|---|
| `clip_directory` | `<Videos>\Sentiment\Clips` | where saved clips go (created when the first one is saved). a clip is named after the app on the recorded monitor and the time, like `Elden-Ring__2026-12-23__14-05-09.mp4`, or `Desktop__...` when no app is open there or the PC is locked. only the program's own name is used, never a window title |
| `recordings_directory` | `<Videos>\Sentiment\Recordings` | where recordings go (created when the first one starts) |
| `buffer_length_seconds` | `30` | how long a clip is once the replay buffer has that much footage (1 to 600). a clip can be up to about 2 seconds longer, never shorter. it is held in memory |
| `output_width` | `1920` | width of the recorded picture, even, 128 to 4096. every monitor is scaled to fit the picture, keeping its aspect ratio (bars where the shapes differ), so a 4K monitor shows whole in a 1080p clip |
| `output_height` | `1080` | height of the recorded picture, even, 128 to 2304 |
| `output_size_follows_monitor` | `false` | `true` records at the size of the captured monitor instead of `output_width` x `output_height` ([more](#output-size-that-follows-the-monitor)) |
| `fps` | `60` | frames per second, 1 to 240. a monitor never delivers more frames than its refresh rate |
| `video_bitrate_kbps` | `8000` | video bitrate. 8000 suits 1080p; for 4K around 25000 to 40000 looks good |
| `audio_bitrate_kbps` | `160` | audio bitrate, of each track |
| `separate_audio_tracks` | `true` | `true` records desktop audio and microphone as two tracks (in that order, named `Desktop audio` and `Microphone`), so an editor can change each one. many players and sites play only the first track, so a clip shared as it is may be heard without the microphone. `false` records one track with both mixed |
| `app_audio_tracks` | `[]` | up to three programs whose sound gets a track of its own instead of being in the desktop audio, by the file name of the program: `["Discord.exe"]` ([more](#programs-with-an-audio-track-of-their-own)). not used while `separate_audio_tracks` is `false` |
| `monitor_index` | `0` | which monitor to capture, counted from 0 in libobs's list; only used while `monitor_id` is empty |
| `monitor_id` | `""` | the monitor to capture by its Windows device path, which stays the same when others are plugged in or out. the engine writes it when a monitor is chosen. if that monitor isn't there when the engine starts, the primary one is captured instead, the launcher says so, and the setting is kept, so the next start finds the monitor again |
| `desktop_audio_device_id` | `"default"` | the speakers or headphones whose sound is recorded, by their WASAPI device id, `"default"` for the default ones, `""` for no desktop audio |
| `microphone_device_id` | `"default"` | the microphone's WASAPI device id, `"default"` for the default one, `""` for no microphone |
| `microphone_noise_reduction` | `false` | `true` takes steady noise, such as a fan or hiss, out of the microphone before it is recorded (with RNNoise). the original sound isn't kept. it costs about 3% of one CPU core ([measured](development/performance.md#microphone-noise-reduction-2026-12-23)) |
| `save_sound` | `"off"` | the sound played when a clip is saved: `"chime"`, `"pop"`, `"bell"`, `"shutter"`, or `"off"` ([more](#save-sound)) |
| `missing_video` | `"fail"` | what to do when the monitor can't be captured: `"fail"` refuses to start, `"black_video"` records black frames with the audio |
| `black_video_files` | `"keep"` | with black video: `"keep"` leaves the MP4 as it is, `"extract_audio"` replaces each clip and recording with an `.m4a` of its audio |
| `disabled_encoder_vendors` | `[]` | hardware encoders never to use, from `"nvidia"`, `"amd"`, `"intel"`, for a PC where one keeps failing. software encoding is the fallback and can't be turned off |
| `auto_arm` | `true` | arm the replay buffer as soon as the engine starts |
| `save_clip_hotkey` | `"ctrl+alt+f10"` | the key combination that saves a clip, from anywhere. one or more of `ctrl`, `alt`, `shift`, `win` plus one key (a letter, a digit, `f1` to `f24`, or `space`, `enter`, `tab`, `escape`, `insert`, `delete`, `home`, `end`, `pageup`, `pagedown`, `up`, `down`, `left`, `right`, `printscreen`), joined by `+`. a modifier is required. if another program already uses the combination the engine says so at startup and keeps running without the hotkey |

`<Videos>` is the user's videos folder.

### Changing settings while the engine runs
after editing the file, run `sentiment-ctl apply-settings` (or send [`settings.apply`](protocol.md#settingsapply)), or restart the engine. saving the file alone changes nothing. a file the engine can't use is refused with the reason, and everything stays as it is

| when it is used | settings |
|---|---|
| at once, keeping the footage in the replay buffer | `clip_directory`, `recordings_directory`, `video_bitrate_kbps`, `microphone_noise_reduction`, `save_sound`, `save_clip_hotkey`, `monitor_id`, `desktop_audio_device_id`, `microphone_device_id` |
| at once, but the replay buffer starts over and **its footage is lost**. while a recording runs these wait until it ends, as they would cut it off | `output_width`, `output_height`, `output_size_follows_monitor`, `fps`, `buffer_length_seconds`, `audio_bitrate_kbps`, `separate_audio_tracks`, `app_audio_tracks`, `disabled_encoder_vendors` |
| the next time the engine starts | `monitor_index` (and an emptied `monitor_id`), `missing_video`, `black_video_files` |

`auto_arm` is about starting, so changing it arms or stops nothing

### Output size that follows the monitor
with `output_size_follows_monitor` on, clips and recordings have the size of the captured monitor, in real pixels and turned the way the monitor is:
- a monitor larger than 4096 x 2304 is scaled down to fit in that, keeping its shape: 5120 x 1440 is recorded at 4096 x 1152, and a 4K monitor on its side at 1296 x 2304. the width is a multiple of 4 and the height even, so up to 3 pixels may go
- while a game or window is captured in place of the monitor, it is scaled to fit the monitor's size
- `output_width` and `output_height` are used if there is no monitor (`missing_video` `"black_video"`), and again once this is turned off
- choosing a monitor of another size makes the replay buffer start over, so **its footage is lost**, as with the settings above. so does changing the monitor's resolution or turning it, once the new size has stayed for 5 seconds: some games change the resolution each time they lose the focus. a recording that runs is never cut off: it keeps its size, and the new one is used after it
- if the monitor is unplugged, the size stays as it was until it is back
- consider `video_bitrate_kbps` too, which doesn't follow the size

### Programs with an audio track of their own
`"app_audio_tracks": ["Discord.exe", "Spotify.exe"]` adds a track with only that program's sound for each, after desktop audio and microphone, in this order and named like the program without `.exe`. the desktop audio has everything else, and is named `Other desktop audio` then, so an editor can turn a voice call or music up, down or off, and nothing is heard twice
- the names are those in Task Manager's Details tab, in any case and without a folder. the processes a program starts count as part of it, and those that these start in turn, as in a program that shows its window with WebView2. so a launcher's track has the games it starts too, unless they have one of their own. of several copies that were started separately the first one found is recorded
- the track is always there, and silent while the program isn't running. one that starts later is heard within a few seconds
- many players and sites play only the first track, so **a clip shared as it is may be heard without these programs**, as without the microphone
- Windows can leave only one program out of its sound, so the desktop audio is put together from every other program that plays:
  - the first moments of a program that has never played before are missing, usually up to about half a second, and possibly more on a busy PC. after that it is captured until it ends
  - Windows's own sounds, such as that of a notification, aren't in it
  - with `desktop_audio_device_id` on `"default"` it has the programs on **every output device**, as with a save sound. with a device chosen by its id it has those that play on that device, with all they play
  - a program that itself started one with a track of its own can't be recorded without that one's first process. **if it only plays short sounds, as a launcher does, it is in no track** while the other one runs. if it has played for 2 seconds without a break, as a game does, it is recorded all the same, and what the other one's first process plays is then in both tracks. browsers play from a helper, so they are only in their own. Windows's shell always counts as the first kind, and a captured game or window always as the second
- if a program can't be captured by itself, Windows can't say which programs play, or there are more than 32 to capture, the desktop audio has the whole PC's sound for as long as that lasts, and the programs' tracks are silent. the log says so the first time
- three is the most, as libobs mixes six tracks and uses three itself
- it needs Windows 10 version 2004 or later; on an older one the tracks stay silent, and the desktop audio has everything. nothing is loaded into the program

### Save sound
the sound plays on Windows's default output device once the clip is written, and is kept out of clips and recordings:
- with `desktop_audio_device_id` on `"default"`, the engine records everything the PC plays except its own sound. this takes in **every output device**, not only the default one, so sound sent to a second device is in the clip too. with `save_sound` off, only the default device is recorded
- with a device chosen by its id, only that device is recorded, and the sound isn't played while that device is also Windows's default, as it would be in the next clip
- it needs Windows 10 version 2004 or later. on an older one the engine says so and plays no sound
- a microphone can still pick the sound up from speakers

### Logs
the engine, overlay and launcher copy what they print to `%LOCALAPPDATA%\Sentiment\logs`, one file per run (`engine-<date>-<time>-<pid>.log`, likewise `overlay-` and `launcher-`, with `-dev` after the name for dev builds); the newest 10 of each are kept. they hold file paths from your PC, so look through one before sharing it

choosing a Display in the launcher's menu, or `monitor.select`, switches the monitor at once. at startup the engine prints the picture size and every monitor libobs sees (with its real size and position), marking the captured one, so you can pick `monitor_index`. the limits are those of H.264 hardware encoders, which the engine uses

the launcher's **Desktop audio** and **Microphone** menus, or `audio.select`, switch these at once and save them. if a saved device isn't there when the engine starts, the default one is captured instead and the setting is kept

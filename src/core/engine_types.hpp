// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::core {

// lifecycle of one output (the replay buffer or a recording)
enum class OutputState {
    stopped,
    active,
    // a stop was requested and the output is writing its last frames
    stopping,
};

// what to capture in place of the monitor: a program's window, or nothing at all
struct CaptureTarget {
    enum class Kind {
        // a game: captured until its program ends, also in the windows it opens later
        game,
        // any window: captured until it closes
        window,
        // waiting for something to capture: no picture, no sound at all, not even the microphone's,
        // and no output runs. the other fields are unused
        standby,
    };
    Kind kind = Kind::window;
    // what clips are named after; empty to name them after the program that is seen
    std::string name;
    // the program the window belongs to
    std::uint32_t process_id = 0;
    // the window's handle (HWND)
    std::uint64_t window = 0;

    bool operator==(const CaptureTarget&) const = default;
};

// why the video encoder is behind
enum class EncoderBehindCause {
    // the size and frame rate are too much for it
    settings_too_high,
    // other programs keep the PC busy, so frames are drawn late and the encoder doesn't get its turn
    pc_busy,
};

// snapshot of what the engine is doing
struct EngineStatus {
    OutputState buffer = OutputState::stopped;
    OutputState recording = OutputState::stopped;
    // a clip save was accepted and hasn't finished yet
    bool saving_clip = false;
    // the id of the monitor being captured; empty when none is
    std::string monitor;
    // the captured monitor stands in for a chosen one that wasn't there
    bool monitor_stand_in = false;
    // what is captured of each kind of audio: a device's id, kDefaultAudioDevice or kNoAudioDevice
    std::string desktop_audio{};
    std::string microphone{};
    // Windows's default device stands in for a chosen one that wasn't there
    bool desktop_audio_stand_in = false;
    bool microphone_stand_in = false;
    // what is captured in place of the monitor; empty for the monitor
    std::optional<CaptureTarget> target{};
    // in standby: the replay buffer is armed once that ends
    bool buffer_waiting = false;
    // why the video encoder has been behind for a while; empty when it keeps up
    std::optional<EncoderBehindCause> encoder_behind{};
};

// the two sources of sound in a recording
enum class AudioKind {
    // what the speakers or headphones play
    desktop,
    microphone,
};

// the device id that follows whatever Windows's default is
inline constexpr const char* kDefaultAudioDevice = "default";
// the device id that captures nothing of that kind
inline constexpr const char* kNoAudioDevice = "";

// an audio device that can be captured
struct AudioDevice {
    // stays the same across restarts
    std::string id;
    // the name Windows shows; may be empty
    std::string name;
    // whether it is Windows's default
    bool is_default = false;
    // whether it is the one chosen by its id (following the default doesn't count)
    bool captured = false;

    bool operator==(const AudioDevice&) const = default;
};

// a monitor that can be captured
struct Monitor {
    // stays the same when other monitors are plugged in or out
    std::string id;
    // the name the monitor gives itself; may be empty
    std::string name;
    int width = 0;
    int height = 0;
    bool primary = false;
    // whether it is the one being captured
    bool captured = false;

    bool operator==(const Monitor&) const = default;
};

// a replay clip written to disk
struct ClipInfo {
    std::filesystem::path path;
    // read from the written file; 0 if the file's length can't be read
    std::chrono::milliseconds duration{0};
};

// a clip in the clip folder
struct SavedClip {
    std::filesystem::path path;
    // read from the file; 0 if it can't be read, e.g. while the clip is still being written
    std::chrono::milliseconds duration{0};
    // when the file was last written, which for a clip nobody edited is when it was saved
    std::chrono::system_clock::time_point saved_at;
};

// some of the clips in the clip folder
struct ClipPage {
    // newest first
    std::vector<SavedClip> clips;
    // how many the folder holds in all
    std::size_t total = 0;
};

// a recording file; duration stays 0 until the recording stops
struct RecordingInfo {
    std::filesystem::path path;
    std::chrono::milliseconds duration{0};
};

// what came of restarting the replay buffer to change what it is made with
struct BufferRestart {
    // a recording is running, so nothing was done: it is never interrupted
    bool refused_for_recording = false;
    // the buffer was armed, and is again without the footage it had
    bool restarted = false;
    // why the change couldn't be made; empty if it was
    std::string change_problem;
    // why the buffer couldn't be armed again; empty if it was, or wasn't armed before
    std::string arm_problem;
};

// why an output stopped
enum class StopReason {
    // a disarm or stop call, or engine shutdown
    requested,
    // the output folder is missing or not writable
    bad_path,
    disk_full,
    // the encoder failed or stopped producing frames
    encoder_failed,
    // the format or encoder settings aren't supported on this machine
    unsupported,
    // a requested stop that never finished, so the output may not be closed yet
    timed_out,
    unknown,
};

// why an accepted clip save produced no clip
enum class SaveFailure {
    // the clip file couldn't be created or written (libobs only logs why, so a full disk can't be
    // told apart), or a disarm cut the save off before the backend started writing it
    write_failed,
    // the save didn't finish in time and was abandoned
    timed_out,
    // the same, because the video encoder is too slow for the size and frame rate
    encoder_behind,
    // the same, because the video encoder is behind on a PC that is busy with other programs
    pc_busy,
};

} // namespace sentiment::core

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <filesystem>

namespace sentiment::core {

// lifecycle of one output (the replay buffer or a recording)
enum class OutputState {
    stopped,
    active,
    // a stop was requested and the output is writing its last frames
    stopping,
};

// snapshot of what the engine is doing
struct EngineStatus {
    OutputState buffer = OutputState::stopped;
    OutputState recording = OutputState::stopped;
    // a clip save was accepted and hasn't finished yet
    bool saving_clip = false;
};

// a replay clip written to disk
struct ClipInfo {
    std::filesystem::path path;
    // not final: libobs doesn't report a clip's length, so this stays only if it can be measured
    std::chrono::milliseconds duration{0};
};

// a recording file; duration stays 0 until the recording stops
struct RecordingInfo {
    std::filesystem::path path;
    std::chrono::milliseconds duration{0};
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
    // not final: libobs only logs save failures, so this stays only if a full disk can be told
    // apart
    disk_full,
    // the clip file couldn't be created or written, or a disarm cut the save off before the backend
    // started writing it
    write_failed,
    // the save didn't finish in time and was abandoned
    timed_out,
};

} // namespace sentiment::core

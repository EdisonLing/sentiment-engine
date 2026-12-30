// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"
#include "obs/encoder_load.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::obs {

// an output the engine drives: the replay buffer or a recording. ObsEngine holds the rules (who
// may start, stop or save, and when to give up); the output does the work, so those rules can be
// tested with a stand-in and the real one with libobs. the outputs share the engine's encoders
class Output {
public:
    virtual ~Output() = default;

    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    // starts the output, which may block while the encoders start. returns why it couldn't, or
    // nothing when it started
    virtual std::optional<std::string> start() = 0;

    // after a failed start: switches to the next video encoder so start() can be tried again;
    // false if there is none left
    virtual bool use_fallback_encoder() = 0;

    // asks the output to stop; it ends with the stopped event. never blocks
    virtual void stop() = 0;

protected:
    Output() = default;
};

// what a replay output reports back. libobs calls these from its own threads while holding its
// locks, so they only record what happened and post it on; they must not call the output
struct ReplayOutputEvents {
    // the output stopped, after stop() or by itself. code is the OBS_OUTPUT_* code libobs reports
    // (success for a requested stop)
    std::function<void(int code)> stopped;
    // a clip save finished: the clip is written to the path
    std::function<void(std::filesystem::path path)> saved;
};

// the replay buffer: the rolling in-memory recording that save() writes out as a clip
class ReplayOutput : public Output {
public:
    // asks the output to save the footage up to now as a clip named after the app (see
    // clip_name_format); it ends with the saved event, or never if the save fails (libobs only logs
    // that). never blocks
    virtual void save(const std::string& app_name) = 0;

    // asks the output to stop without waiting for the encoder to reach this moment, which a slow
    // encoder may take long for. a save that isn't being written yet is dropped. it ends with the
    // stopped event like stop(). never blocks
    virtual void stop_at_once() = 0;

    // clips are written in this directory from now on, without touching the footage. one that is
    // being saved goes in either. never blocks
    virtual void set_clip_directory(const std::filesystem::path& directory) = 0;
};

// creates a replay output that reports to the events. called once per arm
using ReplayOutputFactory = std::function<std::unique_ptr<ReplayOutput>(ReplayOutputEvents)>;

// what a recording output reports back; see ReplayOutputEvents
struct RecordingOutputEvents {
    // the output stopped, after stop() or by itself, with the OBS_OUTPUT_* code libobs reports. the
    // file is closed by the time the output is destroyed
    std::function<void(int code)> stopped;
};

// a recording of everything to one file
class RecordingOutput : public Output {};

// creates a recording output that writes to the file and reports to the events. called once per
// recording
using RecordingOutputFactory =
    std::function<std::unique_ptr<RecordingOutput>(const std::filesystem::path& file, RecordingOutputEvents)>;

// turns a finished clip or recording into the file to report, e.g. by taking the audio out of it,
// and returns that file's path (the same path if there is nothing to change, or the change
// failed: the footage is never lost). called on a worker thread, once the file is complete
using FinishFile = std::function<std::filesystem::path(const std::filesystem::path& file)>;

// how the engine creates its outputs; an empty factory means that output isn't available
// the screen the outputs record, which can be changed while they run. safe to use from any thread
class MonitorCapture {
public:
    virtual ~MonitorCapture() = default;

    // the monitors that can be captured, the captured one marked
    virtual std::vector<core::Monitor> monitors() const = 0;

    // the id of the monitor being captured, empty when none is
    virtual std::string current() const = 0;

    // whether the captured monitor stands in for a chosen one that isn't there
    virtual bool standing_in() const = 0;

    // captures this monitor from now on; false if it already was. throws core::EngineError with
    // unknown_monitor or monitor_not_switchable
    virtual bool select(const std::string& id) = 0;
};

// the window the outputs record in place of the monitor, which can be changed while they run. safe
// to use from any thread
class WindowCapture {
public:
    virtual ~WindowCapture() = default;

    // captures this target from now on, until it is gone; empty for the monitor again. standby lets
    // go of the picture and of both sounds. throws core::EngineError with unknown_window, and then
    // nothing changes
    virtual void capture(const std::optional<core::CaptureTarget>& target) = 0;

    // what is captured in place of the monitor; empty when it is the monitor
    virtual std::optional<core::CaptureTarget> target() const = 0;

    // the name the captured target came with; empty when there is none
    virtual std::string name() const = 0;

protected:
    WindowCapture() = default;
};

// the sound the outputs record, whose devices can be changed while they run. safe to use from any
// thread
class AudioCapture {
public:
    virtual ~AudioCapture() = default;

    // the devices of one kind that can be captured, the chosen one marked
    virtual std::vector<core::AudioDevice> devices(core::AudioKind kind) const = 0;

    // what is captured of this kind: a device's id, the default's or none's
    virtual std::string current(core::AudioKind kind) const = 0;

    // whether the default stands in for a chosen device that isn't there
    virtual bool standing_in(core::AudioKind kind) const = 0;

    // captures this device from now on; false if it already was the choice. throws
    // core::EngineError with unknown_audio_device
    virtual bool select(core::AudioKind kind, const std::string& id) = 0;
};

struct OutputFactories {
    ReplayOutputFactory replay;
    RecordingOutputFactory recording;
    // empty if finished files are reported as they are
    FinishFile finish_file;
    // empty if there is no screen to choose
    std::shared_ptr<MonitorCapture> monitors;
    // empty if the monitor is all that can be captured, or not even that
    std::shared_ptr<WindowCapture> windows;
    // empty if there is no audio to choose
    std::shared_ptr<AudioCapture> audio;
    // the name of the app that is being recorded, which clips are named after; empty text if there
    // is none. must be quick, as a save waits for it. the function is empty if apps can't be told
    std::function<std::string()> visible_app;
    // the frame counts of the video encoder now. called only while an output runs, with the engine's
    // lock held, so it must not block. empty if there is no video to count
    std::function<FrameCounts()> frame_counts;
    // writes a line to the program's log. empty if there is none
    std::function<void(const std::string& line)> log;
};

} // namespace sentiment::obs

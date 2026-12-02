// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace sentiment::obs {

// what a replay output reports back. libobs calls these from its own threads while holding its
// locks, so they only record what happened and post it on; they must not call the output
struct ReplayOutputEvents {
    // the output stopped, after stop() or by itself. code is the OBS_OUTPUT_* code libobs reports
    // (success for a requested stop)
    std::function<void(int code)> stopped;
    // a clip save finished: the clip is written to the path
    std::function<void(std::filesystem::path path)> saved;
};

// the replay buffer output the engine drives: the rolling in-memory recording that save() writes
// out as a clip. ObsEngine holds the rules (who may start, stop or save, and when to give up);
// this does the work, so those rules can be tested with a stand-in and the real one with libobs
class ReplayOutput {
public:
    virtual ~ReplayOutput() = default;

    ReplayOutput(const ReplayOutput&) = delete;
    ReplayOutput& operator=(const ReplayOutput&) = delete;

    // starts the output, which may block while the encoders start. returns why it couldn't, or
    // nothing when it started
    virtual std::optional<std::string> start() = 0;

    // after a failed start: switches to the next video encoder so start() can be tried again;
    // false if there is none left
    virtual bool use_fallback_encoder() = 0;

    // asks the output to stop; it ends with the stopped event. never blocks
    virtual void stop() = 0;

    // asks the output to save the footage up to now; it ends with the saved event, or never if
    // the save fails (libobs only logs that). never blocks
    virtual void save() = 0;

protected:
    ReplayOutput() = default;
};

// creates a replay output that reports to the events. called once per arm
using ReplayOutputFactory = std::function<std::unique_ptr<ReplayOutput>(ReplayOutputEvents)>;

} // namespace sentiment::obs

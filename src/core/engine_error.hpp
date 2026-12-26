// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdexcept>
#include <string>

namespace sentiment::core {

// why an engine call was refused or failed
enum class EngineErrc {
    already_armed,
    not_armed,
    // a clip save is already running; libobs would silently merge the two
    save_in_progress,
    already_recording,
    not_recording,
    // the backend couldn't start an output (e.g. the encoder isn't available)
    start_failed,
    // no monitor with that id can be captured
    unknown_monitor,
    // the engine can't change what it captures, e.g. it started with no monitor
    monitor_not_switchable,
    // the window to capture is closed, or its program has ended
    unknown_window,
    // the engine is in standby, where nothing is recorded
    in_standby,
    // no audio device of that kind has that id
    unknown_audio_device,
    // the engine has no audio capture to change
    audio_not_switchable,
};

// thrown by Engine calls; what() is a message safe to show the user
class EngineError : public std::runtime_error {
public:
    // message explains the failure to the user, e.g. the backend's reason for start_failed
    EngineError(EngineErrc code, const std::string& message)
        : std::runtime_error{message}
        , code_{code}
    {
    }

    // which failure this is, for callers that react to it (e.g. mapping to a protocol code)
    EngineErrc code() const noexcept { return code_; }

private:
    EngineErrc code_;
};

} // namespace sentiment::core

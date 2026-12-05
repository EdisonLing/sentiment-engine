// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"

#include <boost/json/value.hpp>

#include <mutex>
#include <optional>
#include <string>

namespace sentiment::launcher {

// what the engine is doing, as far as the launcher has heard
struct Activity {
    // an engine was reached and has said what is running
    bool connected = false;
    // the replay buffer is armed, so a clip can be saved
    bool clipping = false;
    bool recording = false;
    // the id of the monitor being captured; empty if the engine hasn't said
    std::string monitor{};
    // that monitor stood in for the chosen one when the engine was reached
    bool monitor_stand_in = false;
    // what is captured of each kind of audio ("default", a device's id, or empty for none);
    // nothing if the engine hasn't said
    std::optional<std::string> desktop_audio{};
    std::optional<std::string> microphone{};
    // the default stood in for a chosen audio device when the engine was reached
    bool desktop_audio_stand_in = false;
    bool microphone_stand_in = false;

    bool operator==(const Activity&) const = default;
};

// follows the engine's status and events. safe to use from any thread: the follower's thread
// writes it and the window's thread reads it
class EngineActivity {
public:
    // the engine was reached; status is the result of engine.status
    void on_connected(const boost::json::value& status);

    // the engine went away, or is about to be stopped
    void on_disconnected();

    // applies one notification pushed by the engine; one that is not understood is ignored
    void on_event(const boost::json::value& notification);

    // what is known now
    Activity current() const;

private:
    mutable std::mutex mutex_;
    Activity activity_;
};

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"

#include <optional>
#include <utility>
#include <vector>

namespace sentiment::core {

// passes every engine event on to several listeners, in the order they were given, since an engine
// has one listener and the console and the clients both want the events. the listeners must
// outlive it and be thread-safe like any listener
class EventFanOut : public EngineListener {
public:
    // listeners are not owned; none of them may be null
    explicit EventFanOut(std::vector<EngineListener*> listeners)
        : listeners_{std::move(listeners)}
    {
    }

    // passes the arming on
    void on_buffer_armed() override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_buffer_armed();
        }
    }

    // passes the recording on
    void on_recording_started(const RecordingInfo& recording) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_recording_started(recording);
        }
    }

    // passes the monitor on
    void on_monitor_changed(const std::string& id) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_monitor_changed(id);
        }
    }

    // passes the target on
    void on_capture_target_changed(const std::optional<CaptureTarget>& target) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_capture_target_changed(target);
        }
    }

    // passes the device on
    void on_audio_device_changed(AudioKind kind, const std::string& id) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_audio_device_changed(kind, id);
        }
    }

    // passes the change on
    void on_encoder_behind_changed(std::optional<EncoderBehindCause> cause) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_encoder_behind_changed(cause);
        }
    }

    // passes the save on
    void on_clip_save_started() override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_clip_save_started();
        }
    }

    // passes the clip on
    void on_clip_saved(const ClipInfo& clip) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_clip_saved(clip);
        }
    }

    // passes the failure on
    void on_clip_save_failed(SaveFailure failure) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_clip_save_failed(failure);
        }
    }

    // passes the reason on
    void on_buffer_stopped(StopReason reason) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_buffer_stopped(reason);
        }
    }

    // passes the recording and the reason on
    void on_recording_stopped(const RecordingInfo& recording, StopReason reason) override
    {
        for (EngineListener* listener : listeners_) {
            listener->on_recording_stopped(recording, reason);
        }
    }

private:
    std::vector<EngineListener*> listeners_;
};

} // namespace sentiment::core

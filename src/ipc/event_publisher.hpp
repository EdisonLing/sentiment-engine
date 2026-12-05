// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"

#include <functional>
#include <string>

namespace sentiment::ipc {

// turns engine events into the JSON-RPC notifications of docs/protocol.md and hands each to a
// function that sends it to every client
class EventPublisher : public core::EngineListener {
public:
    // send gets one complete notification per event, from the engine's threads, so it must be
    // thread-safe, return quickly and not throw
    explicit EventPublisher(std::function<void(std::string)> send);

    // buffer.armed
    void on_buffer_armed() override;

    // recording.started
    void on_recording_started(const core::RecordingInfo& recording) override;

    // monitor.changed
    void on_monitor_changed(const std::string& id) override;

    // audio.changed
    void on_audio_device_changed(core::AudioKind kind, const std::string& id) override;

    // clip.saving
    void on_clip_save_started() override;

    // clip.saved
    void on_clip_saved(const core::ClipInfo& clip) override;

    // clip.save_failed
    void on_clip_save_failed(core::SaveFailure failure) override;

    // buffer.stopped
    void on_buffer_stopped(core::StopReason reason) override;

    // recording.stopped
    void on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason) override;

private:
    std::function<void(std::string)> send_;
};

} // namespace sentiment::ipc

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/applied_settings.hpp"
#include "core/engine_listener.hpp"

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::ipc {

// turns engine events into the JSON-RPC notifications of docs/protocol.md and hands each to a
// function that sends it to every client
class EventPublisher : public core::EngineListener {
public:
    // send gets one complete notification per event, from the engine's threads, so it must be
    // thread-safe, return quickly and not throw
    explicit EventPublisher(std::function<void(std::string)> send);

    // for a command that starts an output and replies from another thread than the one events come
    // from: until release(), the next buffer.armed or recording.started and every event behind it
    // wait, so what the start causes never overtakes its reply. events before it still go out
    void hold_from_start();

    // the same for a command that stops outputs too: from now on every event waits until release()
    void hold();

    // the reply was handed over: sends the events that waited, in order
    void release();

    // whether a save was announced (clip.saving) and how it ended hasn't gone out yet
    bool clip_outcome_pending() const;

    // buffer.armed
    void on_buffer_armed() override;

    // recording.started
    void on_recording_started(const core::RecordingInfo& recording) override;

    // monitor.changed
    void on_monitor_changed(const std::string& id) override;

    // capture.target_changed
    void on_capture_target_changed(const std::optional<core::CaptureTarget>& target) override;

    // audio.changed
    void on_audio_device_changed(core::AudioKind kind, const std::string& id) override;

    // encoder.behind
    void on_encoder_behind_changed(std::optional<core::EncoderBehindCause> cause) override;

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

    // settings.applied; not an event of the engine, so whoever applied the settings calls it
    void on_settings_applied(const core::AppliedSettings& settings);

private:
    // notes whether a save's outcome is still to come
    void set_clip_outcome_pending(bool pending);

    // sends the notification, or keeps it while events are held; starts_output marks the two
    // events that a hold begins at
    void publish(std::string message, bool starts_output = false);

    std::function<void(std::string)> send_;
    // held while sending too, so released and new events keep their order
    mutable std::mutex mutex_;
    bool clip_outcome_pending_ = false;
    bool hold_from_start_ = false;
    bool holding_ = false;
    std::vector<std::string> held_;
};

} // namespace sentiment::ipc

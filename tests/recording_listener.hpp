// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"

#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sentiment::test {

// keeps every event the engine reports; callbacks come from engine threads, so it is locked
class RecordingListener : public core::EngineListener {
public:
    // counts the arming
    void on_buffer_armed() override
    {
        const std::lock_guard lock{mutex_};
        ++buffers_armed_;
        order_.push_back("buffer.armed");
    }

    // keeps the recording
    void on_recording_started(const core::RecordingInfo& recording) override
    {
        const std::lock_guard lock{mutex_};
        recordings_started_.push_back(recording);
        order_.push_back("recording.started");
    }

    // keeps the monitor
    void on_monitor_changed(const std::string& id) override
    {
        const std::lock_guard lock{mutex_};
        monitor_changes_.push_back(id);
    }

    // the monitors reported so far
    std::vector<std::string> monitor_changes() const
    {
        const std::lock_guard lock{mutex_};
        return monitor_changes_;
    }

    // keeps the target
    void on_capture_target_changed(const std::optional<core::CaptureTarget>& target) override
    {
        const std::lock_guard lock{mutex_};
        target_changes_.push_back(target);
    }

    // the targets reported so far
    std::vector<std::optional<core::CaptureTarget>> target_changes() const
    {
        const std::lock_guard lock{mutex_};
        return target_changes_;
    }

    // keeps the device
    void on_audio_device_changed(core::AudioKind kind, const std::string& id) override
    {
        const std::lock_guard lock{mutex_};
        audio_changes_.emplace_back(kind, id);
    }

    // the audio devices reported so far
    std::vector<std::pair<core::AudioKind, std::string>> audio_changes() const
    {
        const std::lock_guard lock{mutex_};
        return audio_changes_;
    }

    // keeps the change
    void on_encoder_behind_changed(std::optional<core::EncoderBehindCause> cause) override
    {
        const std::lock_guard lock{mutex_};
        encoder_changes_.push_back(cause);
    }

    // why the encoder was behind at each change reported so far, empty where it kept up
    std::vector<std::optional<core::EncoderBehindCause>> encoder_changes() const
    {
        const std::lock_guard lock{mutex_};
        return encoder_changes_;
    }

    // notes the save
    void on_clip_save_started() override
    {
        const std::lock_guard lock{mutex_};
        order_.push_back("clip.saving");
    }

    // keeps the clip
    void on_clip_saved(const core::ClipInfo& clip) override
    {
        const std::lock_guard lock{mutex_};
        clips_.push_back(clip);
        order_.push_back("clip.saved");
    }

    // keeps the failure
    void on_clip_save_failed(core::SaveFailure failure) override
    {
        const std::lock_guard lock{mutex_};
        save_failures_.push_back(failure);
        order_.push_back("clip.save_failed");
    }

    // keeps the reason
    void on_buffer_stopped(core::StopReason reason) override
    {
        const std::lock_guard lock{mutex_};
        buffer_stops_.push_back(reason);
        order_.push_back("buffer.stopped");
    }

    // keeps the recording and the reason
    void on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason) override
    {
        const std::lock_guard lock{mutex_};
        recordings_.push_back({recording, reason});
        order_.push_back("recording.stopped");
    }

    // the names of the events reported so far, in the order they arrived
    std::vector<std::string> order() const
    {
        const std::lock_guard lock{mutex_};
        return order_;
    }

    // how often the buffer was reported armed
    int buffers_armed() const
    {
        const std::lock_guard lock{mutex_};
        return buffers_armed_;
    }

    // the recordings reported started so far
    std::vector<core::RecordingInfo> recordings_started() const
    {
        const std::lock_guard lock{mutex_};
        return recordings_started_;
    }

    // what was reported so far, oldest first
    std::vector<core::ClipInfo> clips() const
    {
        const std::lock_guard lock{mutex_};
        return clips_;
    }

    // the save failures reported so far
    std::vector<core::SaveFailure> save_failures() const
    {
        const std::lock_guard lock{mutex_};
        return save_failures_;
    }

    // the buffer stop reasons reported so far
    std::vector<core::StopReason> buffer_stops() const
    {
        const std::lock_guard lock{mutex_};
        return buffer_stops_;
    }

    // the recordings that stopped, with why
    std::vector<std::pair<core::RecordingInfo, core::StopReason>> recordings() const
    {
        const std::lock_guard lock{mutex_};
        return recordings_;
    }

private:
    std::vector<std::string> order_;
    int buffers_armed_ = 0;
    std::vector<std::string> monitor_changes_;
    std::vector<std::optional<core::CaptureTarget>> target_changes_;
    std::vector<std::pair<core::AudioKind, std::string>> audio_changes_;
    std::vector<std::optional<core::EncoderBehindCause>> encoder_changes_;
    std::vector<core::RecordingInfo> recordings_started_;
    mutable std::mutex mutex_;
    std::vector<std::pair<core::RecordingInfo, core::StopReason>> recordings_;
    std::vector<core::ClipInfo> clips_;
    std::vector<core::SaveFailure> save_failures_;
    std::vector<core::StopReason> buffer_stops_;
};

} // namespace sentiment::test

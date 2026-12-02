// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"

#include <mutex>
#include <utility>
#include <vector>

namespace sentiment::test {

// keeps every event the engine reports; callbacks come from engine threads, so it is locked
class RecordingListener : public core::EngineListener {
public:
    // keeps the clip
    void on_clip_saved(const core::ClipInfo& clip) override
    {
        const std::lock_guard lock{mutex_};
        clips_.push_back(clip);
    }

    // keeps the failure
    void on_clip_save_failed(core::SaveFailure failure) override
    {
        const std::lock_guard lock{mutex_};
        save_failures_.push_back(failure);
    }

    // keeps the reason
    void on_buffer_stopped(core::StopReason reason) override
    {
        const std::lock_guard lock{mutex_};
        buffer_stops_.push_back(reason);
    }

    // keeps the recording and the reason
    void on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason) override
    {
        const std::lock_guard lock{mutex_};
        recordings_.push_back({recording, reason});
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
    mutable std::mutex mutex_;
    std::vector<std::pair<core::RecordingInfo, core::StopReason>> recordings_;
    std::vector<core::ClipInfo> clips_;
    std::vector<core::SaveFailure> save_failures_;
    std::vector<core::StopReason> buffer_stops_;
};

} // namespace sentiment::test

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"

#include <mutex>
#include <vector>

namespace sentiment::test {

// keeps every event the engine reports; callbacks come from engine threads, so it is locked
class RecordingListener : public core::EngineListener {
public:
    void on_clip_saved(const core::ClipInfo& clip) override
    {
        const std::lock_guard lock{mutex_};
        clips_.push_back(clip);
    }

    void on_clip_save_failed(core::SaveFailure failure) override
    {
        const std::lock_guard lock{mutex_};
        save_failures_.push_back(failure);
    }

    void on_buffer_stopped(core::StopReason reason) override
    {
        const std::lock_guard lock{mutex_};
        buffer_stops_.push_back(reason);
    }

    std::vector<core::ClipInfo> clips() const
    {
        const std::lock_guard lock{mutex_};
        return clips_;
    }

    std::vector<core::SaveFailure> save_failures() const
    {
        const std::lock_guard lock{mutex_};
        return save_failures_;
    }

    std::vector<core::StopReason> buffer_stops() const
    {
        const std::lock_guard lock{mutex_};
        return buffer_stops_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<core::ClipInfo> clips_;
    std::vector<core::SaveFailure> save_failures_;
    std::vector<core::StopReason> buffer_stops_;
};

} // namespace sentiment::test

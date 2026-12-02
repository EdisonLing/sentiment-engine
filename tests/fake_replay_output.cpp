// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_replay_output.hpp"

#include <gtest/gtest.h>
#include <obs-defs.h>

#include <chrono>
#include <string>
#include <thread>
#include <utility>

namespace sentiment::test {

namespace {

// follows the control's script
class FakeReplayOutput final : public sentiment::obs::ReplayOutput {
public:
    explicit FakeReplayOutput(std::shared_ptr<FakeReplayControl> control)
        : control_{std::move(control)}
    {
        ++control_->alive;
    }

    // finishes a clip being written, as libobs does while destroying the output
    ~FakeReplayOutput() override
    {
        if (save_pending_ && control_->finish_save_on_destroy) {
            control_->report_saved("clip.mp4");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{control_->destroy_delay_ms});
        --control_->alive;
    }

    std::optional<std::string> start() override
    {
        ++control_->starts;
        if (control_->failing_starts > 0) {
            --control_->failing_starts;
            return "the encoder could not start";
        }
        return std::nullopt;
    }

    bool use_fallback_encoder() override
    {
        if (control_->fallbacks <= 0) {
            return false;
        }
        --control_->fallbacks;
        ++control_->step_downs;
        return true;
    }

    void stop() override
    {
        ++control_->stops;
        if (!control_->stall && control_->answer_stop) {
            control_->report_stopped(OBS_OUTPUT_SUCCESS);
        }
    }

    void save() override
    {
        ++control_->saves;
        save_pending_ = true;
        if (!control_->stall && control_->answer_save) {
            save_pending_ = false;
            control_->report_saved("clip.mp4");
        }
    }

private:
    std::shared_ptr<FakeReplayControl> control_;
    bool save_pending_ = false;
};

} // namespace

// copies the events out, so the callback runs without the control's mutex
void FakeReplayControl::report_stopped(int code)
{
    if (alive == 0) {
        ADD_FAILURE() << "libobs can't report a stop from a destroyed output";
        return;
    }
    std::optional<sentiment::obs::ReplayOutputEvents> copy;
    {
        std::lock_guard lock{mutex};
        copy = events;
    }
    copy->stopped(code);
}

void FakeReplayControl::report_saved(const std::filesystem::path& path)
{
    if (alive == 0) {
        ADD_FAILURE() << "libobs can't report a clip from a destroyed output";
        return;
    }
    std::optional<sentiment::obs::ReplayOutputEvents> copy;
    {
        std::lock_guard lock{mutex};
        copy = events;
    }
    copy->saved(path);
}

sentiment::obs::ReplayOutputFactory make_fake_replay_output_factory(std::shared_ptr<FakeReplayControl> control)
{
    return [control](sentiment::obs::ReplayOutputEvents events) {
        control->alive_at_last_create = control->alive.load();
        ++control->created;
        {
            std::lock_guard lock{control->mutex};
            control->events = std::move(events);
        }
        return std::make_unique<FakeReplayOutput>(control);
    };
}

} // namespace sentiment::test

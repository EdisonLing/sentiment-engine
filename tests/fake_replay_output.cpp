// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_replay_output.hpp"

#include <obs-defs.h>

#include <string>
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

    ~FakeReplayOutput() override { --control_->alive; }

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
        if (!control_->stall && control_->answer_save) {
            control_->report_saved("clip.mp4");
        }
    }

private:
    std::shared_ptr<FakeReplayControl> control_;
};

} // namespace

// copies the events out, so the callback runs without the control's mutex
void FakeReplayControl::report_stopped(int code)
{
    std::optional<sentiment::obs::ReplayOutputEvents> copy;
    {
        std::lock_guard lock{mutex};
        copy = events;
    }
    copy->stopped(code);
}

void FakeReplayControl::report_saved(const std::filesystem::path& path)
{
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
        ++control->created;
        {
            std::lock_guard lock{control->mutex};
            control->events = std::move(events);
        }
        return std::make_unique<FakeReplayOutput>(control);
    };
}

} // namespace sentiment::test

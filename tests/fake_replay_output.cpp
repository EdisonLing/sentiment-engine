// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_replay_output.hpp"

#include <gtest/gtest.h>
#include <obs-defs.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>

namespace sentiment::test {

namespace {

// the part every stand-in output shares: it follows the control's script
template <typename Interface, typename Control>
class FakeOutput : public Interface {
public:
    // counts the output as alive
    explicit FakeOutput(std::shared_ptr<Control> control)
        : control_{std::move(control)}
    {
        ++control_->alive;
    }

    // destroying takes the time the script says, and counts the output as gone only after it
    ~FakeOutput() override
    {
        std::this_thread::sleep_for(std::chrono::milliseconds{control_->destroy_delay_ms});
        --control_->alive;
    }

    // fails as often as the script says
    std::optional<std::string> start() override
    {
        ++control_->starts;
        if (control_->failing_starts > 0) {
            --control_->failing_starts;
            return "the encoder could not start";
        }
        return std::nullopt;
    }

    // steps down as often as the script offers
    bool use_fallback_encoder() override
    {
        if (control_->fallbacks <= 0) {
            return false;
        }
        --control_->fallbacks;
        ++control_->step_downs;
        return true;
    }

    // reports the stop right away unless the script says libobs stalls or answers later
    void stop() override
    {
        ++control_->stops;
        if (!control_->stall && control_->answer_stop) {
            control_->report_stopped(OBS_OUTPUT_SUCCESS);
        }
    }

protected:
    std::shared_ptr<Control> control_;
};

// the replay buffer stand-in
class FakeReplayOutput final : public FakeOutput<sentiment::obs::ReplayOutput, FakeReplayControl> {
public:
    using FakeOutput::FakeOutput;

    // finishes a clip being written, as libobs does while destroying the output
    ~FakeReplayOutput() override
    {
        if (save_pending_ && control_->finish_save_on_destroy) {
            control_->report_saved("clip.mp4");
        }
    }

    // stalls when the script says that the encoder doesn't get there
    void stop() override
    {
        if (control_->encoder_never_catches_up) {
            ++control_->stops;
            return;
        }
        FakeOutput::stop();
    }

    // counts as a stop, which doesn't wait for the encoder
    void stop_at_once() override
    {
        ++control_->stops_at_once;
        FakeOutput::stop();
    }

    // reports the clip right away unless the script says libobs stalls or answers later
    void save(const std::string& app_name) override
    {
        {
            const std::lock_guard lock{control_->mutex};
            control_->last_app = app_name;
        }
        ++control_->saves;
        save_pending_ = true;
        if (!control_->stall && control_->answer_save) {
            save_pending_ = false;
            control_->report_saved("clip.mp4");
        }
    }

    // notes the directory
    void set_clip_directory(const std::filesystem::path& directory) override
    {
        const std::lock_guard lock{control_->mutex};
        control_->clip_directory = directory;
    }

private:
    bool save_pending_ = false;
};

// the recording stand-in
class FakeRecordingOutput final : public FakeOutput<sentiment::obs::RecordingOutput, FakeRecordingControl> {
public:
    using FakeOutput::FakeOutput;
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

// copies the events out the same way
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

// copies the events out the same way
void FakeRecordingControl::report_stopped(int code)
{
    if (alive == 0) {
        ADD_FAILURE() << "libobs can't report a stop from a destroyed output";
        return;
    }
    std::optional<sentiment::obs::RecordingOutputEvents> copy;
    {
        std::lock_guard lock{mutex};
        copy = events;
    }
    copy->stopped(code);
}

// each factory records the events and the file of the output it creates, and how many outputs
// existed at that moment
sentiment::obs::OutputFactories make_fake_output_factories(std::shared_ptr<FakeReplayControl> replay,
                                                           std::shared_ptr<FakeRecordingControl> recording)
{
    sentiment::obs::OutputFactories factories;
    if (replay) {
        factories.replay = [replay](sentiment::obs::ReplayOutputEvents events) {
            replay->alive_at_last_create = replay->alive.load();
            ++replay->created;
            {
                std::lock_guard lock{replay->mutex};
                replay->events = std::move(events);
            }
            return std::make_unique<FakeReplayOutput>(replay);
        };
    }
    if (recording) {
        factories.recording = [recording](const std::filesystem::path& file,
                                          sentiment::obs::RecordingOutputEvents events) {
            recording->alive_at_last_create = recording->alive.load();
            ++recording->created;
            {
                std::lock_guard lock{recording->mutex};
                recording->last_path = file;
                recording->events = std::move(events);
            }
            return std::make_unique<FakeRecordingOutput>(recording);
        };
    }
    std::shared_ptr<FakeOutputControl> encoder = recording;
    if (replay) {
        encoder = replay;
    }
    if (encoder) {
        factories.frame_counts = [encoder, counts = sentiment::obs::FrameCounts{}]() mutable {
            ++encoder->count_reads;
            counts.frame_rate = 240;
            counts.due += 240;
            counts.encoded = std::min(counts.due, counts.encoded + static_cast<std::uint32_t>(encoder->frames_encoded));
            counts.late += static_cast<std::uint32_t>(encoder->frames_late);
            return counts;
        };
        factories.log = [encoder](const std::string&) { ++encoder->lines_logged; };
    }
    return factories;
}

} // namespace sentiment::test

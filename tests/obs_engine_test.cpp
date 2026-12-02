// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_engine.hpp"

#include "fake_replay_output.hpp"

#include <gtest/gtest.h>

#include <obs-defs.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::core::ClipInfo;
using sentiment::core::EngineErrc;
using sentiment::core::EngineError;
using sentiment::core::EngineListener;
using sentiment::core::OutputState;
using sentiment::core::SaveFailure;
using sentiment::core::StopReason;
using sentiment::obs::Clock;
using sentiment::obs::ObsEngine;
using sentiment::obs::ObsEngineSettings;
using sentiment::test::FakeReplayControl;
using sentiment::test::make_fake_replay_output_factory;

// waits for the condition, polling every 10 ms and giving up after 5 s
template <typename Condition>
bool wait_for(Condition condition)
{
    const auto give_up = Clock::now() + 5s;
    while (!condition()) {
        if (Clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

// keeps every event the engine reports
class RecordingListener : public EngineListener {
public:
    void on_clip_saved(const ClipInfo& clip) override
    {
        const std::lock_guard lock{mutex_};
        clips_.push_back(clip);
    }

    void on_clip_save_failed(SaveFailure failure) override
    {
        const std::lock_guard lock{mutex_};
        save_failures_.push_back(failure);
    }

    void on_buffer_stopped(StopReason reason) override
    {
        const std::lock_guard lock{mutex_};
        buffer_stops_.push_back(reason);
    }

    std::vector<ClipInfo> clips() const
    {
        const std::lock_guard lock{mutex_};
        return clips_;
    }

    std::vector<SaveFailure> save_failures() const
    {
        const std::lock_guard lock{mutex_};
        return save_failures_;
    }

    std::vector<StopReason> buffer_stops() const
    {
        const std::lock_guard lock{mutex_};
        return buffer_stops_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<ClipInfo> clips_;
    std::vector<SaveFailure> save_failures_;
    std::vector<StopReason> buffer_stops_;
};

// an engine on fake outputs, with a listener and short timeouts so stalls end quickly
class ObsEngineTest : public ::testing::Test {
protected:
    void SetUp() override { engine_ = make_engine(); }

    std::unique_ptr<ObsEngine> make_engine()
    {
        ObsEngineSettings settings;
        settings.stop_timeout = 200ms;
        settings.save_timeout = 200ms;
        auto engine = std::make_unique<ObsEngine>(make_fake_replay_output_factory(control_), settings);
        engine->set_listener(&listener_);
        return engine;
    }

    // the code of the EngineError the call throws, or nothing if it doesn't
    template <typename Call>
    static std::optional<EngineErrc> error_of(Call call)
    {
        try {
            call();
        } catch (const EngineError& error) {
            return error.code();
        }
        return std::nullopt;
    }

    std::shared_ptr<FakeReplayControl> control_ = std::make_shared<FakeReplayControl>();
    RecordingListener listener_;
    std::unique_ptr<ObsEngine> engine_;
};

TEST_F(ObsEngineTest, ArmsAndDisarmsWithOneStopEvent)
{
    engine_->arm_buffer();
    EXPECT_EQ(engine_->status().buffer, OutputState::active);

    engine_->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::requested});
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
    EXPECT_TRUE(wait_for([&] { return control_->alive == 0; }));
}

TEST_F(ObsEngineTest, RefusesCallsThatDontFitTheState)
{
    EXPECT_EQ(error_of([&] { engine_->disarm_buffer(); }), EngineErrc::not_armed);
    EXPECT_EQ(error_of([&] { engine_->save_clip(); }), EngineErrc::not_armed);

    engine_->arm_buffer();
    EXPECT_EQ(error_of([&] { engine_->arm_buffer(); }), EngineErrc::already_armed);
    EXPECT_EQ(control_->created, 1);
}

TEST_F(ObsEngineTest, SavesAClipWithOneEvent)
{
    engine_->arm_buffer();
    engine_->save_clip();

    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));
    ASSERT_EQ(listener_.clips().size(), 1u);
    EXPECT_EQ(listener_.clips()[0].path, "clip.mp4");
    EXPECT_FALSE(engine_->status().saving_clip);
    EXPECT_TRUE(listener_.save_failures().empty());
}

// guards against: two saves at once, which libobs would silently merge into one clip
// expected: the second save is refused while the first runs, the status shows the save, and a new
// save is accepted once the first has ended
// how: hold the output's answer back, ask twice, then report the clip
TEST_F(ObsEngineTest, RefusesASecondSaveWhileOneIsRunning)
{
    control_->answer_save = false;
    engine_->arm_buffer();
    engine_->save_clip();
    EXPECT_TRUE(engine_->status().saving_clip);
    EXPECT_EQ(error_of([&] { engine_->save_clip(); }), EngineErrc::save_in_progress);
    EXPECT_EQ(control_->saves, 1);

    control_->report_saved("first.mp4");
    ASSERT_TRUE(wait_for([&] { return !engine_->status().saving_clip; }));
    EXPECT_NO_THROW(engine_->save_clip());
}

// guards against: a clip being lost because the buffer was disarmed while it was being written
// expected: the stop and the clip are both reported, the clip after the stop, and the output is
// destroyed
// how: ask for a save, disarm, then report the stop before the clip, as libobs does when the
// muxer is still writing
TEST_F(ObsEngineTest, FinishesASaveThatIsRunningWhenDisarmed)
{
    control_->answer_save = false;
    control_->answer_stop = false;
    engine_->arm_buffer();
    engine_->save_clip();
    engine_->disarm_buffer();
    EXPECT_EQ(engine_->status().buffer, OutputState::stopping);
    EXPECT_EQ(error_of([&] { engine_->save_clip(); }), EngineErrc::not_armed);

    control_->report_stopped(OBS_OUTPUT_SUCCESS);
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    control_->report_saved("last.mp4");
    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));
    EXPECT_EQ(listener_.clips()[0].path, "last.mp4");
    EXPECT_TRUE(listener_.save_failures().empty());
}

TEST_F(ObsEngineTest, ReportsAnOutputThatStopsByItself)
{
    engine_->arm_buffer();
    control_->report_stopped(OBS_OUTPUT_ENCODE_ERROR);

    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::encoder_failed});
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
    EXPECT_TRUE(wait_for([&] { return control_->alive == 0; }));
    EXPECT_NO_THROW(engine_->arm_buffer());
}

// guards against: no recording on a PC whose best encoder can't start, and against a start that
// failed for good leaving the engine stuck as starting
// expected: a failed start steps down and tries again on the same output; when nothing is left to
// step down to, arming throws start_failed with the reason and the engine can arm again
// how: script the output to fail twice with two step-downs available, then to fail with none
TEST_F(ObsEngineTest, StepsDownAfterAFailedStartAndGivesUpWhenNothingIsLeft)
{
    control_->failing_starts = 2;
    control_->fallbacks = 2;
    engine_->arm_buffer();
    EXPECT_EQ(control_->starts, 3);
    EXPECT_EQ(control_->step_downs, 2);
    EXPECT_EQ(control_->created, 1);
    engine_->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return engine_->status().buffer == OutputState::stopped; }));

    control_->failing_starts = 1;
    control_->fallbacks = 0;
    try {
        engine_->arm_buffer();
        FAIL() << "arming should have failed";
    } catch (const EngineError& error) {
        EXPECT_EQ(error.code(), EngineErrc::start_failed);
        EXPECT_NE(std::string{error.what()}.find("the encoder could not start"), std::string::npos);
    }
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
    EXPECT_TRUE(wait_for([&] { return control_->alive == 0; }));
    EXPECT_NO_THROW(engine_->arm_buffer());
}

TEST(ObsEngineFactoryTest, ReportsAnOutputThatCantBeCreatedAsAFailedStart)
{
    ObsEngine engine{[](sentiment::obs::ReplayOutputEvents) -> std::unique_ptr<sentiment::obs::ReplayOutput> {
        throw std::runtime_error{"no encoder"};
    }};
    try {
        engine.arm_buffer();
        FAIL() << "arming should have failed";
    } catch (const EngineError& error) {
        EXPECT_EQ(error.code(), EngineErrc::start_failed);
        EXPECT_STREQ(error.what(), "no encoder");
    }
    EXPECT_EQ(engine.status().buffer, OutputState::stopped);
}

// guards against: an arm racing a stop in progress, which would start a second output while the
// first is still being torn down
// expected: arm waits until the stop has finished, then arms with a new output
// how: hold the stop's answer back, arm from another thread, check it waits, then report the stop
TEST_F(ObsEngineTest, ArmWaitsForAStopInProgress)
{
    control_->answer_stop = false;
    engine_->arm_buffer();
    engine_->disarm_buffer();

    std::atomic<bool> armed = false;
    std::thread arming{[&] {
        engine_->arm_buffer();
        armed = true;
    }};
    std::this_thread::sleep_for(100ms);
    EXPECT_FALSE(armed);
    EXPECT_EQ(control_->created, 1);

    control_->report_stopped(OBS_OUTPUT_SUCCESS);
    arming.join();
    EXPECT_TRUE(armed);
    EXPECT_EQ(control_->created, 2);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
}

// guards against: an output that never answers a stop keeping the engine stuck as stopping, and
// against that output's late answer, when it finally comes, stopping the next run
// expected: at the stop timeout the engine reports the stop with reason unknown and can arm again;
// a stop signal from the abandoned run is ignored by the new one
// how: stall the output, disarm, wait for the report, arm again, then deliver the old run's signal
TEST_F(ObsEngineTest, GivesUpOnAStopThatNeverFinishesAndIgnoresItsLateSignal)
{
    control_->stall = true;
    engine_->arm_buffer();
    sentiment::obs::ReplayOutputEvents first_run = *control_->events;
    engine_->disarm_buffer();

    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::unknown});
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);

    control_->stall = false;
    engine_->arm_buffer();
    first_run.stopped(OBS_OUTPUT_SUCCESS);
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
    EXPECT_EQ(listener_.buffer_stops().size(), 1u);
}

TEST_F(ObsEngineTest, GivesUpOnASaveThatNeverFinishes)
{
    control_->stall = true;
    engine_->arm_buffer();
    engine_->save_clip();

    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::timed_out});
    EXPECT_FALSE(engine_->status().saving_clip);
    EXPECT_TRUE(listener_.clips().empty());
}

// guards against: the engine going away with an armed buffer or a clip still being written, which
// loses the clip or leaves a stuck output behind
// expected: the destructor stops the output and waits for the clip, which is reported before it
// returns
// how: save without an answer, destroy the engine, and let the clip arrive from another thread
TEST_F(ObsEngineTest, DestructorStopsTheOutputAndWaitsForAClipBeingSaved)
{
    ObsEngineSettings settings;
    settings.stop_timeout = 5s;
    auto engine = std::make_unique<ObsEngine>(make_fake_replay_output_factory(control_), settings);
    engine->set_listener(&listener_);
    control_->answer_save = false;
    engine->arm_buffer();
    engine->save_clip();

    std::thread late_clip{[&] {
        std::this_thread::sleep_for(100ms);
        control_->report_saved("late.mp4");
    }};
    engine.reset();
    late_clip.join();

    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::requested});
    ASSERT_EQ(listener_.clips().size(), 1u);
    EXPECT_EQ(listener_.clips()[0].path, "late.mp4");
    EXPECT_EQ(control_->alive, 0);
}

TEST_F(ObsEngineTest, DestructorGivesUpOnAnOutputThatNeverStops)
{
    control_->stall = true;
    engine_->arm_buffer();
    engine_.reset();
    EXPECT_EQ(control_->alive, 0);
}

// guards against: a listener being destroyed while a callback into it is still running
// expected: set_listener doesn't return until the running callback has
// how: block a callback, replace the listener from another thread, and check that it waits
TEST(ObsEngineListenerTest, ReplacingTheListenerWaitsForARunningCallback)
{
    class BlockingListener : public EngineListener {
    public:
        void on_buffer_stopped(StopReason) override
        {
            inside.set_value();
            release.get_future().wait();
        }
        std::promise<void> inside;
        std::promise<void> release;
    };

    auto control = std::make_shared<FakeReplayControl>();
    ObsEngine engine{make_fake_replay_output_factory(control)};
    BlockingListener listener;
    engine.set_listener(&listener);
    engine.arm_buffer();
    engine.disarm_buffer();
    listener.inside.get_future().wait();

    std::atomic<bool> replaced = false;
    std::thread replacing{[&] {
        engine.set_listener(nullptr);
        replaced = true;
    }};
    std::this_thread::sleep_for(100ms);
    EXPECT_FALSE(replaced);

    listener.release.set_value();
    replacing.join();
    EXPECT_TRUE(replaced);
}

} // namespace

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_engine.hpp"

#include "fake_replay_output.hpp"
#include "recording_listener.hpp"
#include "temp_directory.hpp"
#include "test_mp4.hpp"

#include <gtest/gtest.h>

#include <obs-defs.h>

#include <atomic>
#include <filesystem>
#include <chrono>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace core = sentiment::core;
using namespace std::chrono_literals;
using sentiment::core::CaptureTarget;
using sentiment::core::EncoderBehindCause;
using sentiment::core::EngineErrc;
using sentiment::core::EngineError;
using sentiment::core::EngineListener;
using sentiment::core::OutputState;
using sentiment::core::SaveFailure;
using sentiment::core::StopReason;
using sentiment::obs::Clock;
using sentiment::obs::ObsEngine;
using sentiment::obs::ObsEngineSettings;
using sentiment::test::FakeRecordingControl;
using sentiment::test::FakeReplayControl;
using sentiment::test::TempDirectory;
using sentiment::test::RecordingListener;
using sentiment::test::make_fake_output_factories;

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

// what is reported when the settings are too much for the encoder, and when it keeps up again
constexpr std::optional kTooSlow{EncoderBehindCause::settings_too_high};
constexpr std::optional<EncoderBehindCause> kKeepsUp{};

// an engine on fake outputs, with a listener and short timeouts so stalls end quickly
class ObsEngineTest : public ::testing::Test {
protected:
    void SetUp() override { engine_ = make_engine(); }

    std::unique_ptr<ObsEngine> make_engine()
    {
        ObsEngineSettings settings;
        settings.stop_timeout = 200ms;
        settings.save_timeout = 200ms;
        settings.longest_save = longest_save_;
        settings.destroy_timeout = 1s;
        settings.recordings_directory = directory_.path();
        settings.encoder_check_interval = 5ms;
        auto engine = std::make_unique<ObsEngine>(make_fake_output_factories(control_, recording_), settings);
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
    std::shared_ptr<FakeRecordingControl> recording_ = std::make_shared<FakeRecordingControl>();
    TempDirectory directory_;
    RecordingListener listener_;
    std::chrono::milliseconds longest_save_ = 600ms;
    std::unique_ptr<ObsEngine> engine_;
};

// the same with far more time for a clip that the encoder delays, and an output that saves a clip only
// when the test says so
class LateClipTest : public ObsEngineTest {
protected:
    LateClipTest()
    {
        longest_save_ = 30s;
        control_->answer_save = false;
    }

    // arms, lets the encoder fall behind and asks for a clip, then waits for longer than the save
    // timeout
    void save_a_late_clip()
    {
        control_->frames_encoded = 120;
        engine_->arm_buffer();
        ASSERT_TRUE(wait_for([&] { return !listener_.encoder_changes().empty(); }));
        engine_->save_clip();
        std::this_thread::sleep_for(500ms);
        ASSERT_TRUE(listener_.save_failures().empty());
        ASSERT_TRUE(engine_->status().saving_clip);
    }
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

// guards against: a client never learning that the buffer started (so a status badge stays dark),
// hearing it twice, hearing it for a start that failed, or hearing it after the stop that followed
// expected: one buffer.armed per successful arm, none for a failed one, and it comes before the
// stop of an output that fails right after starting
// how: arm, fail the output at once and compare the order of events; then fail an arm for good
TEST_F(ObsEngineTest, ReportsEachSuccessfulArmOnceAndBeforeALaterStop)
{
    engine_->arm_buffer();
    control_->report_stopped(OBS_OUTPUT_ENCODE_ERROR);
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_EQ(listener_.order(), (std::vector<std::string>{"buffer.armed", "buffer.stopped"}));
    ASSERT_TRUE(wait_for([&] { return control_->alive == 0; }));

    control_->failing_starts = 1;
    control_->fallbacks = 0;
    EXPECT_THROW(engine_->arm_buffer(), EngineError);
    EXPECT_FALSE(engine_->status().buffer == OutputState::active);
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(listener_.buffers_armed(), 1);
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

TEST_F(ObsEngineTest, ListsTheClipsOfItsFolder)
{
    EXPECT_EQ(engine_->clips(10, 0).total, 0u);

    ObsEngineSettings settings;
    settings.clip_directory = directory_.path();
    const ObsEngine engine{make_fake_output_factories(control_), settings};
    sentiment::test::write_test_mp4(directory_.path() / "clip.mp4", 1000, 7000);
    const auto page = engine.clips(10, 0);
    ASSERT_EQ(page.clips.size(), 1u);
    EXPECT_EQ(page.clips[0].path, directory_.path() / "clip.mp4");
    EXPECT_EQ(page.total, 1u);
}

// guards against: clips named after the wrong moment's app, or a clip lost because its app couldn't
// be told
// expected: each save is named after the app visible when it is asked for, and one whose app can't
// be found is still saved, with no name
// how: change what the stand-in sees between saves, then make it throw
TEST_F(ObsEngineTest, NamesEachClipAfterTheAppVisibleAtTheSave)
{
    std::string visible = "Elden Ring";
    auto factories = make_fake_output_factories(control_);
    factories.visible_app = [&visible] {
        if (visible.empty()) {
            throw std::runtime_error{"no desktop"};
        }
        return visible;
    };
    ObsEngine engine{std::move(factories)};
    engine.set_listener(&listener_);
    engine.arm_buffer();
    std::size_t saved = 0;
    for (const std::string app : {"Elden Ring", "Notepad", ""}) {
        visible = app;
        engine.save_clip();
        ++saved;
        ASSERT_TRUE(wait_for([&] { return listener_.clips().size() == saved; }));
        EXPECT_EQ(control_->last_app, app);
    }
}

// guards against: "saving" shown after the clip it announces (and then forever), or for a save
// that was refused
// expected: each accepted save reports clip.saving once, ahead of its saved or failed event
// how: save a clip the output finishes at once, ask for one it never finishes, and ask again while
// that one runs; compare the order of events
// note: posting the event after asking the output would still pass, as it would almost always
// beat the finisher thread that reports the clip; the order in save_clip is what rules that out
TEST_F(ObsEngineTest, ReportsASaveStartingBeforeItEnds)
{
    engine_->arm_buffer();
    engine_->save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));

    control_->answer_save = false;
    engine_->save_clip();
    EXPECT_EQ(error_of([&] { engine_->save_clip(); }), EngineErrc::save_in_progress);
    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));

    EXPECT_EQ(listener_.order(), (std::vector<std::string>{"buffer.armed", "clip.saving", "clip.saved",
                                                           "clip.saving", "clip.save_failed"}));
}

// guards against: a clip reported with no length, or a clip that can't be read failing the report
// expected: the clip's duration is the one in its file, and 0 when the file has none
// how: report a saved file made with a 7 s movie header, then one that doesn't exist
TEST_F(ObsEngineTest, ReportsTheClipLengthFromTheFile)
{
    const auto clip = directory_.path() / "clip.mp4";
    sentiment::test::write_test_mp4(clip, 1000, 7000);
    control_->answer_save = false;
    engine_->arm_buffer();
    engine_->save_clip();
    control_->report_saved(clip);
    ASSERT_TRUE(wait_for([&] { return listener_.clips().size() == 1; }));
    EXPECT_EQ(listener_.clips()[0].path, clip);
    EXPECT_EQ(listener_.clips()[0].duration, 7000ms);

    engine_->save_clip();
    control_->report_saved(directory_.path() / "missing.mp4");
    ASSERT_TRUE(wait_for([&] { return listener_.clips().size() == 2; }));
    EXPECT_EQ(listener_.clips()[1].duration, 0ms);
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

// guards against: a clip being lost because the buffer was disarmed while it was being written.
// libobs finishes the clip while it destroys the output and reports it as the last act, so an
// engine that stops listening first, or destroys the output without waiting, never sees it
// expected: the stop and then the clip are both reported, once each, and nothing else
// how: ask for a save, disarm, report the stop; the stand-in finishes the clip while it is destroyed
TEST_F(ObsEngineTest, FinishesASaveThatIsRunningWhenDisarmed)
{
    control_->answer_save = false;
    control_->answer_stop = false;
    control_->finish_save_on_destroy = true;
    engine_->arm_buffer();
    engine_->save_clip();
    engine_->disarm_buffer();
    EXPECT_EQ(engine_->status().buffer, OutputState::stopping);
    EXPECT_EQ(error_of([&] { engine_->save_clip(); }), EngineErrc::not_armed);

    control_->report_stopped(OBS_OUTPUT_SUCCESS);
    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));
    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::requested});
    EXPECT_EQ(listener_.clips().size(), 1u);
    EXPECT_TRUE(listener_.save_failures().empty());
    EXPECT_FALSE(engine_->status().saving_clip);
}

// guards against: a save that the stop cut off (libobs never started writing it) leaving the
// caller waiting for the whole save timeout
// expected: once the output is gone the save is reported as failed (write_failed), well before the
// save timeout
// how: ask for a save, disarm, report the stop; the stand-in never reports the clip. the save
// timeout is 5 s and the failure must arrive within 2 s
TEST_F(ObsEngineTest, ReportsASaveThatTheStopCutOffWithoutWaitingForItsTimeout)
{
    ObsEngineSettings settings;
    settings.stop_timeout = 200ms;
    settings.save_timeout = 5s;
    auto engine = std::make_unique<ObsEngine>(make_fake_output_factories(control_), settings);
    engine->set_listener(&listener_);
    control_->answer_save = false;
    control_->answer_stop = false;
    engine->arm_buffer();
    engine->save_clip();
    engine->disarm_buffer();

    const auto started = Clock::now();
    control_->report_stopped(OBS_OUTPUT_SUCCESS);
    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_LT(Clock::now() - started, 2s);
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::write_failed});
    EXPECT_TRUE(listener_.clips().empty());
    EXPECT_FALSE(engine->status().saving_clip);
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
    sentiment::obs::OutputFactories factories;
    factories.replay = [](sentiment::obs::ReplayOutputEvents) -> std::unique_ptr<sentiment::obs::ReplayOutput> {
        throw std::runtime_error{"no encoder"};
    };
    ObsEngine engine{std::move(factories)};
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

// guards against: a new output starting while the old one is still being destroyed, when both
// would hold the shared encoders and the old one may still be writing a clip
// expected: arming right after the stop waits until the old output is gone
// how: make destroying the output take 300 ms, disarm, arm at once, and check that no output
// existed when the new one was created
TEST_F(ObsEngineTest, ArmWaitsForTheOldOutputToBeDestroyed)
{
    control_->destroy_delay_ms = 300;
    engine_->arm_buffer();
    engine_->disarm_buffer();
    engine_->arm_buffer();

    EXPECT_EQ(control_->created, 2);
    EXPECT_EQ(control_->alive_at_last_create, 0);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
}

// guards against: an output that never answers a stop keeping the engine stuck as stopping, and
// against that output's late answer, when it finally comes, stopping the next run
// expected: at the stop timeout the engine reports the stop with reason timed_out and can arm again;
// a stop signal from the abandoned run is ignored by the new one
// how: stall the output, disarm, wait for the report, arm again, then deliver the old run's signal
TEST_F(ObsEngineTest, GivesUpOnAStopThatNeverFinishesAndIgnoresItsLateSignal)
{
    control_->stall = true;
    engine_->arm_buffer();
    sentiment::obs::ReplayOutputEvents first_run = *control_->events;
    engine_->disarm_buffer();

    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::timed_out});
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);

    control_->stall = false;
    engine_->arm_buffer();
    first_run.stopped(OBS_OUTPUT_SUCCESS);
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
    EXPECT_EQ(listener_.buffer_stops().size(), 1u);
}

// guards against: turning the buffer off, or a changed setting, waiting out the stop timeout while the
// encoder is too slow, with a timed_out that looks like clipping broke
// expected: both stops are reported as requested, and the buffer runs again after the change
// how: an encoder that never reaches the moment of a stop; change something, then disarm
TEST_F(ObsEngineTest, StopsTheBufferWithoutWaitingForASlowEncoder)
{
    control_->encoder_never_catches_up = true;
    engine_->arm_buffer();
    EXPECT_TRUE(engine_->reconfigure([] {}).restarted);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
    engine_->disarm_buffer();

    ASSERT_TRUE(wait_for([&] { return listener_.buffer_stops().size() == 2; }));
    EXPECT_EQ(listener_.buffer_stops(), (std::vector{StopReason::requested, StopReason::requested}));
}

// guards against: a clip lost because the buffer was turned off right after it was asked for, when
// libobs hasn't begun to write it
// expected: the stop waits for the encoder while the clip is being saved, and no longer once it is saved
// how: hold the clip back, disarm and look which stop was asked for, then again with the clip saved
TEST_F(ObsEngineTest, DoesNotCutOffASaveToStopSooner)
{
    control_->answer_save = false;
    engine_->arm_buffer();
    engine_->save_clip();
    engine_->disarm_buffer();
    EXPECT_EQ(control_->stops, 1);
    EXPECT_EQ(control_->stops_at_once, 0);

    control_->answer_save = true;
    engine_->arm_buffer();
    engine_->save_clip();
    ASSERT_TRUE(wait_for([&] { return listener_.clips().size() == 1; }));
    engine_->disarm_buffer();
    EXPECT_EQ(control_->stops, 2);
    EXPECT_EQ(control_->stops_at_once, 1);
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

TEST_F(ObsEngineTest, SaysASaveFailedBecauseTheEncoderIsTooSlow)
{
    control_->stall = true;
    control_->frames_encoded = 120;
    engine_->arm_buffer();
    engine_->save_clip();

    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::encoder_behind});
}

// guards against: a clip reported as failed although libobs writes it a little later, when the encoder
// has reached the moment it was asked for
// expected: no failure while the encoder is on its way, however long after the save timeout, and the
// clip once it is written. a second save is refused meanwhile, as libobs would drop the first for it
TEST_F(LateClipTest, WaitsForAClipWhileTheEncoderIsOnItsWay)
{
    save_a_late_clip();
    EXPECT_EQ(error_of([&] { engine_->save_clip(); }), EngineErrc::save_in_progress);

    control_->report_saved("late.mp4");
    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));
    EXPECT_EQ(listener_.clips()[0].path, "late.mp4");
    EXPECT_TRUE(listener_.save_failures().empty());
    EXPECT_FALSE(engine_->status().saving_clip);
}

// guards against: waiting up to the limit for a clip that can't come any more
// expected: a failure soon after the encoder has caught up without a clip
TEST_F(LateClipTest, GivesUpWhenTheEncoderGotThereWithoutAClip)
{
    save_a_late_clip();
    control_->frames_encoded = 1'000'000;
    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::timed_out});
}

// expected: the same for an encoder that gets nothing done any more, with the encoder as the reason
TEST_F(LateClipTest, GivesUpWhenTheEncoderStandsStill)
{
    save_a_late_clip();
    control_->frames_encoded = 0;
    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::encoder_behind});
}

// guards against: a changed setting that hangs until a late clip is done
// expected: the clip gets the save timeout from then on, and the buffer runs again soon after
TEST_F(LateClipTest, AChangedSettingWaitsNoLongerThanTheSaveTimeout)
{
    save_a_late_clip();
    const auto started = Clock::now();
    EXPECT_TRUE(engine_->reconfigure([] {}).restarted);
    EXPECT_LT(Clock::now() - started, 3s);
    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::encoder_behind});
}

// guards against: an engine that waits for a late clip once more when it goes away, after a shutdown
// has waited for it already
// expected: the buffer is stopped at once, and the save is reported as failed
TEST_F(LateClipTest, GoingAwayDropsAClipThatHadItsTime)
{
    save_a_late_clip();
    engine_.reset();
    EXPECT_EQ(control_->stops_at_once, 1);
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::write_failed});
}

// guards against: an overload nobody hears about, one reported over and over, or one that is still
// reported when the encoder keeps up again
// expected: one event when it falls behind and one when it recovers, with the status saying the same
// how: let the stand-in encode half the frames for far longer than it takes to tell, then let it catch up
TEST_F(ObsEngineTest, ReportsOnceThatTheEncoderFellBehindAndOnceThatItRecovered)
{
    engine_->arm_buffer();
    control_->frames_encoded = 120;
    ASSERT_TRUE(wait_for([&] { return !listener_.encoder_changes().empty(); }));
    EXPECT_EQ(engine_->status().encoder_behind, kTooSlow);
    const int reads = control_->count_reads;
    ASSERT_TRUE(wait_for([&] { return control_->count_reads > reads + 30; }));
    EXPECT_EQ(listener_.encoder_changes(), std::vector{kTooSlow});

    control_->frames_encoded = 960;
    ASSERT_TRUE(wait_for([&] { return listener_.encoder_changes().size() > 1; }));
    EXPECT_EQ(listener_.encoder_changes(), (std::vector{kTooSlow, kKeepsUp}));
    EXPECT_FALSE(engine_->status().encoder_behind);
}

// guards against: a second output starting checks of its own, so that a spike half as long would count
// expected: the counts are read once when the first output starts, and not again for the second
// how: arm and record with an hour between checks, and count the reads
TEST_F(ObsEngineTest, ASecondOutputSharesTheEncoderChecks)
{
    ObsEngineSettings settings;
    settings.recordings_directory = directory_.path();
    settings.encoder_check_interval = 1h;
    auto engine = std::make_unique<ObsEngine>(make_fake_output_factories(control_, recording_), settings);
    engine->arm_buffer();
    engine->start_recording();
    EXPECT_EQ(control_->count_reads, 1);
}

// guards against: blaming a new encoder for what the one before left behind. libobs drops the frames
// that were still waiting when an encoder stops, so they are never encoded
// expected: after a change that makes the encoder fast enough, it keeps up again and stays that way
// how: fall behind, reconfigure, which takes less than a check, and go on without ever catching up
TEST_F(ObsEngineTest, DoesNotBlameANewEncoderForWhatTheLastOneLeftBehind)
{
    control_->frames_encoded = 120;
    engine_->arm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.encoder_changes().empty(); }));
    control_->frames_encoded = 240;
    ASSERT_TRUE(engine_->reconfigure([] {}).restarted);
    ASSERT_TRUE(wait_for([&] { return listener_.encoder_changes().size() > 1; }));
    const int reads = control_->count_reads;
    ASSERT_TRUE(wait_for([&] { return control_->count_reads > reads + 30; }));
    EXPECT_EQ(listener_.encoder_changes(), (std::vector{kTooSlow, kKeepsUp}));
}

// guards against: telling people to lower their settings when other programs are the problem
// expected: an encoder that is behind while many frames are drawn late is reported with that cause, and
// so is a clip that isn't written in time meanwhile
TEST_F(ObsEngineTest, SaysWhenTheEncoderIsBehindBecauseThePcIsBusy)
{
    control_->answer_save = false;
    control_->frames_encoded = 120;
    control_->frames_late = 200;
    engine_->arm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.encoder_changes().empty(); }));
    EXPECT_EQ(listener_.encoder_changes(), std::vector{std::optional{EncoderBehindCause::pc_busy}});
    EXPECT_EQ(engine_->status().encoder_behind, EncoderBehindCause::pc_busy);

    engine_->save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener_.save_failures().empty(); }));
    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::pc_busy});
}

// guards against: a PC that is always busy filling the log
// expected: nothing is logged while the encoder keeps up, and only so many lines when it doesn't
// how: watch the lines with an encoder that keeps up, then with one that never does, for more checks
// than are logged
TEST_F(ObsEngineTest, LogsOnlySoManyChecksOfTheEncoder)
{
    ObsEngineSettings settings;
    settings.encoder_check_interval = 1ms;
    auto engine = std::make_unique<ObsEngine>(make_fake_output_factories(control_, recording_), settings);
    engine->arm_buffer();
    ASSERT_TRUE(wait_for([&] { return control_->count_reads > 5; }));
    EXPECT_EQ(control_->lines_logged, 0);
    control_->frames_encoded = 120;
    ASSERT_TRUE(wait_for([&] { return control_->count_reads > sentiment::obs::kEncoderChecksToLog + 10; }));
    EXPECT_EQ(control_->lines_logged, sentiment::obs::kEncoderChecksToLog);
}

// guards against: checking the encoder for nothing while the engine is idle, or an overload that
// outlives the output it was about
// expected: no reads without an output; the overload ends with the last output, not with the first of
// two; a new start checks again
// how: arm and record with an encoder that is too slow, stop one after the other, and count the reads
TEST_F(ObsEngineTest, ChecksTheEncoderOnlyWhileAnOutputRuns)
{
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(control_->count_reads, 0);

    control_->frames_encoded = 120;
    engine_->arm_buffer();
    engine_->start_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.encoder_changes().empty(); }));
    engine_->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    const int reads = control_->count_reads;
    ASSERT_TRUE(wait_for([&] { return control_->count_reads > reads + 5; }));
    EXPECT_EQ(listener_.encoder_changes(), std::vector{kTooSlow});

    engine_->stop_recording();
    ASSERT_TRUE(wait_for([&] { return listener_.encoder_changes().size() > 1; }));
    EXPECT_EQ(listener_.encoder_changes(), (std::vector{kTooSlow, kKeepsUp}));
    EXPECT_FALSE(engine_->status().encoder_behind);
    const int reads_after = control_->count_reads;
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(control_->count_reads, reads_after);

    engine_->arm_buffer();
    EXPECT_TRUE(wait_for([&] { return listener_.encoder_changes().size() > 2; }));
}

// guards against: the engine going away with an armed buffer or a clip still being written, which
// loses the clip or leaves a stuck output behind
// expected: the destructor stops the output and the clip is reported before it returns
// how: save without an answer and destroy the engine; the stand-in finishes the clip while it is
// destroyed
TEST_F(ObsEngineTest, DestructorStopsTheOutputAndReportsAClipBeingSaved)
{
    control_->answer_save = false;
    control_->finish_save_on_destroy = true;
    engine_->arm_buffer();
    engine_->save_clip();
    engine_.reset();

    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::requested});
    EXPECT_EQ(listener_.clips().size(), 1u);
    EXPECT_EQ(control_->alive, 0);
}

// guards against: the engine going away while a save is still running and never reporting it,
// when the save timeout is longer than the stop timeout the destructor waits for
// expected: the save is reported as failed before the destructor returns
// how: the output never answers, with a save timeout longer than the stop's
TEST_F(ObsEngineTest, DestructorReportsASaveThatNeverFinishes)
{
    ObsEngineSettings settings;
    settings.stop_timeout = 100ms;
    settings.save_timeout = 600ms;
    auto engine = std::make_unique<ObsEngine>(make_fake_output_factories(control_), settings);
    engine->set_listener(&listener_);
    control_->stall = true;
    engine->arm_buffer();
    engine->save_clip();
    engine.reset();

    EXPECT_EQ(listener_.save_failures(), std::vector{SaveFailure::write_failed});
    EXPECT_EQ(control_->alive, 0);
}

TEST_F(ObsEngineTest, DestructorGivesUpOnAnOutputThatNeverStops)
{
    control_->stall = true;
    engine_->arm_buffer();
    engine_.reset();
    EXPECT_EQ(control_->alive, 0);
}

TEST_F(ObsEngineTest, StartsAndStopsARecordingWithItsPath)
{
    const core::RecordingInfo started = engine_->start_recording();
    EXPECT_EQ(started.path.parent_path(), directory_.path());
    EXPECT_EQ(started.path.extension(), ".mp4");
    EXPECT_EQ(started.path, recording_->last_path);
    EXPECT_EQ(engine_->status().recording, OutputState::active);

    std::this_thread::sleep_for(60ms);
    engine_->stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    ASSERT_EQ(listener_.recordings().size(), 1u);
    EXPECT_EQ(listener_.recordings()[0].first.path, started.path);
    EXPECT_GE(listener_.recordings()[0].first.duration, 50ms);
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::requested);
    EXPECT_EQ(engine_->status().recording, OutputState::stopped);
    EXPECT_EQ(recording_->alive, 0);
}

// guards against: a client never learning that a recording started, or being told for one that
// failed to start, or in the wrong order with its stop
// expected: one recording.started with the path start_recording returned, before the stop
// how: record, stop, and compare the events; then fail a start with an unusable folder
TEST_F(ObsEngineTest, ReportsEachStartedRecordingWithItsPath)
{
    const core::RecordingInfo started = engine_->start_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings_started().empty(); }));
    ASSERT_EQ(listener_.recordings_started().size(), 1u);
    EXPECT_EQ(listener_.recordings_started()[0].path, started.path);

    engine_->stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.order(), (std::vector<std::string>{"recording.started", "recording.stopped"}));

    recording_->failing_starts = 1;
    recording_->fallbacks = 0;
    EXPECT_THROW(engine_->start_recording(), EngineError);
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(listener_.recordings_started().size(), 1u);
}

TEST_F(ObsEngineTest, RefusesRecordingCallsThatDontFitTheState)
{
    EXPECT_EQ(error_of([&] { engine_->stop_recording(); }), EngineErrc::not_recording);

    engine_->start_recording();
    EXPECT_EQ(error_of([&] { engine_->start_recording(); }), EngineErrc::already_recording);
    EXPECT_EQ(recording_->created, 1);
}

TEST_F(ObsEngineTest, CantRecordWithoutAFolderOrAFactory)
{
    ObsEngine no_folder{make_fake_output_factories(control_, recording_)};
    EXPECT_EQ(error_of([&] { no_folder.start_recording(); }), EngineErrc::start_failed);

    ObsEngineSettings settings;
    settings.recordings_directory = directory_.path();
    ObsEngine no_factory{make_fake_output_factories(control_), settings};
    EXPECT_EQ(error_of([&] { no_factory.start_recording(); }), EngineErrc::start_failed);
    EXPECT_EQ(recording_->created, 0);
}

// guards against: the buffer and a recording interfering, so that starting or stopping one stops
// the other or blocks its clips
// expected: both run at once with their own state, a clip saves while recording, and stopping one
// leaves the other running
// how: start both, save a clip, stop the recording, then the buffer
TEST_F(ObsEngineTest, RecordsWhileTheBufferIsArmed)
{
    engine_->arm_buffer();
    engine_->start_recording();
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
    EXPECT_EQ(engine_->status().recording, OutputState::active);

    engine_->save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));

    engine_->stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
    EXPECT_TRUE(listener_.buffer_stops().empty());

    engine_->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_EQ(listener_.recordings().size(), 1u);
}

TEST_F(ObsEngineTest, ReportsARecordingThatStopsByItself)
{
    const core::RecordingInfo started = engine_->start_recording();
    recording_->report_stopped(OBS_OUTPUT_NO_SPACE);

    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.recordings()[0].first.path, started.path);
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::disk_full);
    EXPECT_EQ(engine_->status().recording, OutputState::stopped);
    EXPECT_NO_THROW(engine_->start_recording());
}

// guards against: a recording reported as stopped while its file is still open, so the caller
// moves, reads or deletes a file that isn't complete
// expected: the stop is reported only after the output is destroyed, which closes the file
// how: destroying the output takes 200 ms, and the listener notes how many outputs exist when the
// stop is reported
TEST_F(ObsEngineTest, ReportsARecordingStopOnlyAfterTheOutputIsGone)
{
    class AliveProbe : public EngineListener {
    public:
        explicit AliveProbe(const FakeRecordingControl& control)
            : control_{control}
        {
        }
        void on_recording_stopped(const sentiment::core::RecordingInfo&, StopReason) override
        {
            alive_when_reported = control_.alive.load();
            reported = true;
        }
        std::atomic<int> alive_when_reported = -1;
        std::atomic<bool> reported = false;

    private:
        const FakeRecordingControl& control_;
    };

    AliveProbe probe{*recording_};
    engine_->set_listener(&probe);
    recording_->destroy_delay_ms = 200;
    engine_->start_recording();
    engine_->stop_recording();

    ASSERT_TRUE(wait_for([&] { return probe.reported.load(); }));
    EXPECT_EQ(probe.alive_when_reported, 0);
    engine_->set_listener(nullptr);
}

// guards against: a recording that starts while the old one is still being closed, which could
// write the same file or hold the encoders twice
// expected: starting right after the stop waits until the old output is gone
// how: make destroying the output take 300 ms, stop, start as soon as the status says stopped (the
// output is then still being destroyed), and check that no output existed when the new one was
// created
TEST_F(ObsEngineTest, StartRecordingWaitsForTheOldOutputToBeDestroyed)
{
    recording_->destroy_delay_ms = 300;
    engine_->start_recording();
    engine_->stop_recording();
    ASSERT_TRUE(wait_for([&] { return engine_->status().recording == OutputState::stopped; }));
    engine_->start_recording();

    EXPECT_EQ(recording_->created, 2);
    EXPECT_EQ(recording_->alive_at_last_create, 0);
    EXPECT_EQ(engine_->status().recording, OutputState::active);
}

// guards against: a recording stop that never finishes keeping the engine stuck as stopping, or its
// late signal ending the next recording
// expected: at the stop timeout the recording is reported as stopped with reason timed_out, a new
// one can start, and the old run's signal is ignored
// how: stall the output, stop, wait for the report, start again, then deliver the old run's signal
TEST_F(ObsEngineTest, GivesUpOnARecordingStopThatNeverFinishes)
{
    recording_->stall = true;
    engine_->start_recording();
    sentiment::obs::RecordingOutputEvents first_run = *recording_->events;
    engine_->stop_recording();

    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::timed_out);
    EXPECT_EQ(engine_->status().recording, OutputState::stopped);

    recording_->stall = false;
    engine_->start_recording();
    first_run.stopped(OBS_OUTPUT_SUCCESS);
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(engine_->status().recording, OutputState::active);
    EXPECT_EQ(listener_.recordings().size(), 1u);
}

// guards against: a start that waits on a stop sleeping on after the stop ends, because nothing woke
// it. with a destroy that never returns it would wait for good
// expected: once the stop is over, by timeout or by libobs's report, the start waits no longer than
// the destroy timeout for the old output, then fails
// how: ask to start while the recording is stopping and make destroying it take far longer than the
// destroy timeout, once for each way a stop ends. the destroy does end, so a missed wake-up shows as
// a late success instead of a hang
TEST_F(ObsEngineTest, AStartWaitingOnAStopGivesUpWhenTheOutputWontClose)
{
    ObsEngineSettings settings;
    settings.stop_timeout = 300ms;
    settings.destroy_timeout = 200ms;
    settings.recordings_directory = directory_.path();
    ObsEngine engine{make_fake_output_factories(control_, recording_), settings};
    recording_->destroy_delay_ms = 1500;
    recording_->answer_stop = false;

    engine.start_recording();
    engine.stop_recording();
    EXPECT_EQ(error_of([&] { engine.start_recording(); }), EngineErrc::start_failed);

    ASSERT_TRUE(wait_for([&] { return recording_->alive == 0; }));
    std::this_thread::sleep_for(100ms);
    engine.start_recording();
    engine.stop_recording();
    std::jthread report{[&] {
        std::this_thread::sleep_for(100ms);
        recording_->report_stopped(OBS_OUTPUT_SUCCESS);
    }};
    EXPECT_EQ(error_of([&] { engine.start_recording(); }), EngineErrc::start_failed);
}

// guards against: the time allowed for closing the old output being counted from the start request,
// so a stop that takes long uses it all up and the start fails without having waited
// expected: the destroy timeout is counted from the end of the stop
// how: a stop that ends at its 600 ms timeout, a destroy timeout of 300 ms and a 100 ms destroy
TEST_F(ObsEngineTest, AStartAfterASlowStopStillWaitsForTheOldOutput)
{
    ObsEngineSettings settings;
    settings.stop_timeout = 600ms;
    settings.destroy_timeout = 300ms;
    settings.recordings_directory = directory_.path();
    ObsEngine engine{make_fake_output_factories(control_, recording_), settings};
    recording_->destroy_delay_ms = 100;
    recording_->answer_stop = false;

    engine.start_recording();
    engine.stop_recording();
    EXPECT_NO_THROW(engine.start_recording());
    EXPECT_EQ(recording_->alive_at_last_create, 0);
}

// guards against: an output whose start failed being destroyed on the caller's thread, which a stuck
// libobs would hang, or being forgotten while it still holds the encoders
// expected: the failed start returns without waiting for the destroy, and the next start waits for it
// how: fail a start of an output that takes 600 ms to destroy, time the failure, then start again
TEST_F(ObsEngineTest, AFailedStartDestroysItsOutputInTheBackground)
{
    control_->destroy_delay_ms = 600;
    control_->failing_starts = 1;
    const auto before = Clock::now();
    EXPECT_EQ(error_of([&] { engine_->arm_buffer(); }), EngineErrc::start_failed);
    EXPECT_LT(Clock::now() - before, 400ms);

    engine_->arm_buffer();
    EXPECT_EQ(control_->alive_at_last_create, 0);
}

// guards against: the shared encoders being changed under an output that runs, which would leave
// two outputs on different encoders (or race on the encoder set)
// expected: after a failed start, an output steps down to the next encoder only while the other
// output is idle; with the other running the start fails without stepping down
// how: fail a recording start twice, with the buffer armed and then with it disarmed, and the
// same the other way round
TEST_F(ObsEngineTest, StepsDownTheEncoderOnlyWhileTheOtherOutputIsIdle)
{
    engine_->arm_buffer();
    recording_->failing_starts = 1;
    recording_->fallbacks = 1;
    EXPECT_EQ(error_of([&] { engine_->start_recording(); }), EngineErrc::start_failed);
    EXPECT_EQ(recording_->step_downs, 0);

    engine_->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return engine_->status().buffer == OutputState::stopped && control_->alive == 0; }));
    recording_->failing_starts = 1;
    EXPECT_NO_THROW(engine_->start_recording());
    EXPECT_EQ(recording_->step_downs, 1);

    control_->failing_starts = 1;
    control_->fallbacks = 1;
    EXPECT_EQ(error_of([&] { engine_->arm_buffer(); }), EngineErrc::start_failed);
    EXPECT_EQ(control_->step_downs, 0);
}

// guards against: the engine going away mid-recording and leaving an unfinished file or no report
// expected: the destructor stops the recording, and the stop is reported before it returns
// how: destroy the engine while recording
TEST_F(ObsEngineTest, DestructorFinishesARecording)
{
    const core::RecordingInfo started = engine_->start_recording();
    engine_.reset();

    ASSERT_EQ(listener_.recordings().size(), 1u);
    EXPECT_EQ(listener_.recordings()[0].first.path, started.path);
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::requested);
    EXPECT_EQ(recording_->alive, 0);
}

TEST_F(ObsEngineTest, ReportsARecordingThatCantBeCreatedAsAFailedStart)
{
    ObsEngineSettings settings;
    settings.recordings_directory = directory_.path();
    sentiment::obs::OutputFactories factories;
    factories.recording = [](const std::filesystem::path&,
                             sentiment::obs::RecordingOutputEvents) -> std::unique_ptr<sentiment::obs::RecordingOutput> {
        throw std::runtime_error{"no file"};
    };
    ObsEngine engine{std::move(factories), settings};

    EXPECT_EQ(error_of([&] { engine.start_recording(); }), EngineErrc::start_failed);
    EXPECT_EQ(engine.status().recording, OutputState::stopped);
}

TEST_F(ObsEngineTest, ReportsAFolderThatCantBeUsedAsAFailedStart)
{
    const std::filesystem::path file = directory_.path() / "not a folder";
    std::ofstream{file};
    ObsEngineSettings settings;
    settings.recordings_directory = file / "inside";
    ObsEngine engine{make_fake_output_factories(control_, recording_), settings};

    EXPECT_EQ(error_of([&] { engine.start_recording(); }), EngineErrc::start_failed);
    EXPECT_EQ(recording_->created, 0);
    EXPECT_EQ(engine.status().recording, OutputState::stopped);
}

// guards against: an output that is slow to destroy holding up the event thread, and with it every
// timer and event of the engine, such as the watchdog that ends a stuck stop
// expected: while one output takes a second to be destroyed, a stuck stop of the other output is
// still ended at its timeout
// how: stop a recording whose destroy takes 1 s, and at once disarm a buffer that never stops
// (timeout 200 ms), then time how long the buffer's timed_out takes
TEST_F(ObsEngineTest, ASlowDestroyDoesNotDelayTheTimersOfTheOtherOutput)
{
    recording_->destroy_delay_ms = 1000;
    engine_->start_recording();
    engine_->arm_buffer();
    control_->stall = true;

    const auto before = Clock::now();
    engine_->stop_recording();
    engine_->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_LT(Clock::now() - before, 700ms);
    EXPECT_EQ(listener_.buffer_stops(), std::vector{StopReason::timed_out});
}

// guards against: libobs hanging while it closes a recording's output, which would leave the stop
// unreported for good, and every later start waiting for it
// expected: at the destroy timeout the stop is reported as timed_out, the report that follows when
// the output finally goes is dropped, and a start that was waiting for the output fails
// how: make destroying the output take 1.2 s with a destroy timeout of 200 ms, stop, then start at
// once, and wait for the late destroy
TEST_F(ObsEngineTest, ReportsARecordingStopAsTimedOutWhenTheOutputWontClose)
{
    ObsEngineSettings settings;
    settings.destroy_timeout = 200ms;
    settings.recordings_directory = directory_.path();
    ObsEngine engine{make_fake_output_factories(control_, recording_), settings};
    engine.set_listener(&listener_);

    recording_->destroy_delay_ms = 1200;
    const auto started = engine.start_recording();
    engine.stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.recordings()[0].first.path, started.path);
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::timed_out);
    EXPECT_EQ(recording_->alive, 1);

    EXPECT_EQ(error_of([&] { engine.start_recording(); }), EngineErrc::start_failed);
    EXPECT_EQ(recording_->created, 1);

    ASSERT_TRUE(wait_for([&] { return recording_->alive == 0; }));
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(listener_.recordings().size(), 1u);
    EXPECT_NO_THROW(engine.start_recording());
}

// the file the test's finish function makes of a finished file: next to it, with another extension
std::filesystem::path finished_name(const std::filesystem::path& file)
{
    std::filesystem::path finished = file;
    return finished.replace_extension(".m4a");
}

// guards against: a clip reported with the file it was before the engine's finish step, or with the
// length of the finished file instead of the one it was saved as
// expected: clip.saved carries the path the finish function returned and the length read from the
// saved file, and the finish function ran once, on a thread other than the test's
// how: save a clip whose file has a 7 s movie header, finish it into an .m4a name
TEST_F(ObsEngineTest, ReportsTheFinishedFileOfAClip)
{
    const auto clip = directory_.path() / "clip.mp4";
    sentiment::test::write_test_mp4(clip, 1000, 7000);
    std::atomic<int> calls = 0;
    std::atomic<bool> on_test_thread = false;
    const auto test_thread = std::this_thread::get_id();
    auto factories = make_fake_output_factories(control_);
    factories.finish_file = [&](const std::filesystem::path& file) {
        ++calls;
        on_test_thread = std::this_thread::get_id() == test_thread;
        return finished_name(file);
    };
    ObsEngine engine{std::move(factories)};
    engine.set_listener(&listener_);

    control_->answer_save = false;
    engine.arm_buffer();
    engine.save_clip();
    control_->report_saved(clip);
    ASSERT_TRUE(wait_for([&] { return listener_.clips().size() == 1; }));
    EXPECT_EQ(listener_.clips()[0].path, finished_name(clip));
    EXPECT_EQ(listener_.clips()[0].duration, 7000ms);
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(on_test_thread);
    engine.set_listener(nullptr);
}

// guards against: a recording's file being finished (and the original deleted) while libobs still
// has it open, or after the stop was already reported with the original path
// expected: the finish function runs once, after the output is destroyed, and the stop is reported
// with the finished path
// how: finish function that notes how many outputs are alive when it runs
TEST_F(ObsEngineTest, FinishesARecordingOnlyAfterTheOutputIsGone)
{
    std::atomic<int> alive_at_finish = -1;
    std::atomic<int> calls = 0;
    auto factories = make_fake_output_factories(control_, recording_);
    factories.finish_file = [&](const std::filesystem::path& file) {
        alive_at_finish = recording_->alive.load();
        ++calls;
        return finished_name(file);
    };
    ObsEngineSettings settings;
    settings.recordings_directory = directory_.path();
    ObsEngine engine{std::move(factories), settings};
    engine.set_listener(&listener_);
    recording_->destroy_delay_ms = 150;

    const auto started = engine.start_recording();
    engine.stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.recordings()[0].first.path, finished_name(started.path));
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::requested);
    EXPECT_EQ(alive_at_finish, 0);
    EXPECT_EQ(calls, 1);
    engine.set_listener(nullptr);
}

// guards against: a recording that the destroy timeout already reported being finished afterwards,
// which would delete a file the client was told about, and that file still being written
// expected: the timed_out report names the original path, and the finish function never runs
// how: destroy takes 1 s with a destroy timeout of 200 ms, then wait for the late destroy
TEST_F(ObsEngineTest, DoesNotFinishARecordingThatWasReportedAsTimedOut)
{
    std::atomic<int> calls = 0;
    auto factories = make_fake_output_factories(control_, recording_);
    factories.finish_file = [&](const std::filesystem::path& file) {
        ++calls;
        return finished_name(file);
    };
    ObsEngineSettings settings;
    settings.destroy_timeout = 200ms;
    settings.recordings_directory = directory_.path();
    ObsEngine engine{std::move(factories), settings};
    engine.set_listener(&listener_);
    recording_->destroy_delay_ms = 1000;

    const auto started = engine.start_recording();
    engine.stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.recordings()[0].first.path, started.path);
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::timed_out);

    ASSERT_TRUE(wait_for([&] { return recording_->alive == 0; }));
    std::this_thread::sleep_for(150ms);
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(listener_.recordings().size(), 1u);
    engine.set_listener(nullptr);
}

// guards against: slow file work holding up the event thread (and with it every timer), or being
// cut short or lost when the engine is destroyed
// expected: while a finish takes 600 ms a stuck stop of the buffer still ends at its 200 ms
// timeout, and destroying the engine meanwhile waits and still reports the recording
// how: finish function that sleeps; stop a recording, then disarm a buffer that never stops
TEST_F(ObsEngineTest, SlowFileWorkNeitherBlocksTheTimersNorGetsLost)
{
    auto factories = make_fake_output_factories(control_, recording_);
    factories.finish_file = [&](const std::filesystem::path& file) {
        std::this_thread::sleep_for(600ms);
        return finished_name(file);
    };
    ObsEngineSettings settings;
    settings.stop_timeout = 200ms;
    settings.recordings_directory = directory_.path();
    auto engine = std::make_unique<ObsEngine>(std::move(factories), settings);
    engine->set_listener(&listener_);

    const auto started = engine->start_recording();
    engine->arm_buffer();
    control_->stall = true;
    engine->stop_recording();
    const auto before = Clock::now();
    engine->disarm_buffer();
    ASSERT_TRUE(wait_for([&] { return !listener_.buffer_stops().empty(); }));
    EXPECT_LT(Clock::now() - before, 450ms);
    EXPECT_TRUE(listener_.recordings().empty());

    engine.reset();
    ASSERT_EQ(listener_.recordings().size(), 1u);
    EXPECT_EQ(listener_.recordings()[0].first.path, finished_name(started.path));
}

// guards against: a finish function that throws losing the report, or leaving the engine waiting
// for a result that never comes
// expected: the original file is reported, and the engine can be destroyed
// how: a finish function that always throws
TEST_F(ObsEngineTest, ReportsTheOriginalFileWhenFinishingItThrows)
{
    auto factories = make_fake_output_factories(control_, recording_);
    factories.finish_file = [](const std::filesystem::path&) -> std::filesystem::path {
        throw std::runtime_error{"finish failed"};
    };
    ObsEngineSettings settings;
    settings.recordings_directory = directory_.path();
    auto engine = std::make_unique<ObsEngine>(std::move(factories), settings);
    engine->set_listener(&listener_);

    const auto started = engine->start_recording();
    engine->stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener_.recordings().empty(); }));
    EXPECT_EQ(listener_.recordings()[0].first.path, started.path);
    EXPECT_EQ(listener_.recordings()[0].second, StopReason::requested);
    engine.reset();
}

// guards against: the engine being destroyed while libobs finishes a clip as it destroys the output
// (its last act), so the file work is submitted after the engine started shutting its threads
// down and the clip is never reported
// expected: the clip is reported, with the finished path, before the destructor returns
// how: disarm by destroying the engine with a save pending that the output finishes on destroy
TEST_F(ObsEngineTest, DestructorWaitsForFileWorkOfAClipSavedWhileDestroying)
{
    auto factories = make_fake_output_factories(control_);
    factories.finish_file = [](const std::filesystem::path& file) {
        std::this_thread::sleep_for(100ms);
        return finished_name(file);
    };
    auto engine = std::make_unique<ObsEngine>(std::move(factories));
    engine->set_listener(&listener_);
    control_->answer_save = false;
    control_->finish_save_on_destroy = true;
    engine->arm_buffer();
    engine->save_clip();

    engine.reset();
    ASSERT_EQ(listener_.clips().size(), 1u);
    EXPECT_EQ(listener_.clips()[0].path, finished_name("clip.mp4"));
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
    ObsEngine engine{make_fake_output_factories(control)};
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

// a capture over a list of ids, as the engine drives it
class FakeMonitorCapture : public sentiment::obs::MonitorCapture {
public:
    std::vector<sentiment::core::Monitor> monitors() const override { return {{.id = "a"}, {.id = "b"}}; }
    std::string current() const override { return captured; }
    bool standing_in() const override { return stand_in; }
    bool select(const std::string& id) override
    {
        if (id != "a" && id != "b") {
            throw EngineError{EngineErrc::unknown_monitor, "no"};
        }
        stand_in = false;
        return std::exchange(captured, id) != id;
    }

    std::string captured = "a";
    bool stand_in = true;
};

// guards against: a monitor switch that stops the buffer (losing its footage), or clients not
// hearing of it
// expected: the buffer stays armed, status names the new monitor, and one event per real change
// how: switch an armed engine, choose the same monitor again, then one that doesn't exist
TEST(ObsEngineMonitorTest, SwitchesTheCaptureWithoutTouchingTheOutputs)
{
    auto control = std::make_shared<FakeReplayControl>();
    auto factories = make_fake_output_factories(control);
    factories.monitors = std::make_shared<FakeMonitorCapture>();
    RecordingListener listener;
    {
        ObsEngine engine{std::move(factories)};
        engine.set_listener(&listener);
        engine.arm_buffer();
        EXPECT_EQ(engine.status().monitor, "a");
        EXPECT_TRUE(engine.status().monitor_stand_in);

        engine.select_monitor("b");
        EXPECT_FALSE(engine.status().monitor_stand_in);
        engine.select_monitor("b");
        EXPECT_THROW(engine.select_monitor("z"), EngineError);
        EXPECT_EQ(engine.status().monitor, "b");
        EXPECT_EQ(engine.status().buffer, OutputState::active);
        EXPECT_EQ(engine.monitors().size(), 2u);
    }
    EXPECT_EQ(listener.monitor_changes(), std::vector<std::string>{"b"});
}

// a window capture that only remembers what it was told, as the engine drives it
class FakeWindowCapture : public sentiment::obs::WindowCapture {
public:
    void capture(const std::optional<sentiment::core::CaptureTarget>& target) override
    {
        if (target && target->kind != sentiment::core::CaptureTarget::Kind::standby && target->window == 0) {
            throw EngineError{EngineErrc::unknown_window, "no"};
        }
        captured = target;
    }
    std::optional<sentiment::core::CaptureTarget> target() const override { return captured; }
    std::string name() const override { return captured ? captured->name : std::string{}; }

    std::optional<sentiment::core::CaptureTarget> captured;
};

// guards against: a switch between a window and the monitor that stops the buffer (losing its
// footage) or a recording
// expected: both go on, the capture gets each target and its end, and a refusal reaches the caller
// how: switch an engine that is armed and records to a window, to one that isn't there, and back
TEST(ObsEngineWindowTest, SwitchesToAWindowWithoutTouchingTheOutputs)
{
    auto factories = make_fake_output_factories(std::make_shared<FakeReplayControl>());
    const auto windows = std::make_shared<FakeWindowCapture>();
    factories.windows = windows;
    ObsEngine engine{std::move(factories)};
    engine.arm_buffer();
    const sentiment::core::CaptureTarget target{sentiment::core::CaptureTarget::Kind::game, "Elden Ring", 7, 42};
    engine.set_capture_target(target);
    EXPECT_EQ(windows->captured, target);
    EXPECT_THROW(engine.set_capture_target(sentiment::core::CaptureTarget{}), EngineError);
    EXPECT_EQ(windows->captured, target);
    engine.set_capture_target(std::nullopt);
    EXPECT_FALSE(windows->captured);
    EXPECT_EQ(engine.status().buffer, OutputState::active);
}

// guards against: going back to the monitor being an error although no window was captured
// expected: a window is refused, no window is fine
TEST(ObsEngineWindowTest, RefusesAWindowWithNothingToPutItInPlaceOf)
{
    ObsEngine engine{make_fake_output_factories(std::make_shared<FakeReplayControl>())};
    EXPECT_NO_THROW(engine.set_capture_target(std::nullopt));
    try {
        engine.set_capture_target(sentiment::core::CaptureTarget{.window = 42});
        FAIL() << "expected a refusal";
    } catch (const EngineError& error) {
        EXPECT_EQ(error.code(), EngineErrc::monitor_not_switchable);
    }
}

// an engine with something to capture and both outputs
class ObsEngineStandbyTest : public ::testing::Test {
protected:
    ObsEngineStandbyTest()
    {
        auto factories = make_fake_output_factories(buffer_, recording_);
        factories.monitors = std::make_shared<FakeMonitorCapture>();
        factories.windows = std::make_shared<FakeWindowCapture>();
        ObsEngineSettings settings;
        settings.recordings_directory = folder_.path();
        engine_ = std::make_unique<ObsEngine>(std::move(factories), settings);
        engine_->set_listener(&listener_);
    }

    sentiment::test::TempDirectory folder_;
    std::shared_ptr<FakeReplayControl> buffer_ = std::make_shared<FakeReplayControl>();
    std::shared_ptr<FakeRecordingControl> recording_ = std::make_shared<FakeRecordingControl>();
    RecordingListener listener_;
    std::unique_ptr<ObsEngine> engine_;
    const CaptureTarget standby_{.kind = CaptureTarget::Kind::standby};
    const CaptureTarget game_{.kind = CaptureTarget::Kind::game, .name = "Game", .process_id = 5, .window = 42};
};

// guards against: anything still being recorded in standby, and a buffer that stays off once a game
// is there
// expected: both outputs have stopped when the call returns, saves and recordings are refused, and
// the next target arms the buffer again; one that is gone leaves the engine in standby
// how: go to standby with both outputs running, twice, try each command, then name a game
TEST_F(ObsEngineStandbyTest, StopsEverythingUntilThereIsATarget)
{
    engine_->arm_buffer();
    engine_->start_recording();
    engine_->set_capture_target(standby_);
    engine_->set_capture_target(standby_);
    auto status = engine_->status();
    EXPECT_EQ(status.target, standby_);
    EXPECT_EQ(status.buffer, OutputState::stopped);
    EXPECT_EQ(status.recording, OutputState::stopped);
    EXPECT_TRUE(status.buffer_waiting);
    for (const auto& command : {std::function<void()>{[&] { engine_->save_clip(); }},
                                std::function<void()>{[&] { engine_->start_recording(); }}}) {
        try {
            command();
            ADD_FAILURE() << "it was accepted";
        } catch (const EngineError& error) {
            EXPECT_EQ(error.code(), EngineErrc::in_standby);
        }
    }
    EXPECT_THROW(engine_->set_capture_target(CaptureTarget{.kind = CaptureTarget::Kind::game}), EngineError);
    EXPECT_EQ(engine_->status().target, standby_);
    EXPECT_EQ(buffer_->created, 1);

    engine_->set_capture_target(game_);
    status = engine_->status();
    EXPECT_EQ(status.target, game_);
    EXPECT_EQ(status.buffer, OutputState::active);
    EXPECT_EQ(status.recording, OutputState::stopped);
    EXPECT_FALSE(status.buffer_waiting);
    ASSERT_TRUE(wait_for([&] { return listener_.buffers_armed() == 2; }));
    EXPECT_EQ(listener_.target_changes(), (std::vector<std::optional<CaptureTarget>>{standby_, game_}));
}

// guards against: a buffer that was off being armed by a game, and a choice made in standby being lost
// expected: the buffer is armed after standby exactly if it was last asked for
// how: arm and disarm in standby, and end it with a game or a monitor
TEST_F(ObsEngineStandbyTest, RemembersWhetherTheBufferIsWanted)
{
    engine_->set_capture_target(standby_);
    EXPECT_FALSE(engine_->status().buffer_waiting);
    engine_->set_capture_target(game_);
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);

    engine_->set_capture_target(standby_);
    engine_->arm_buffer();
    engine_->arm_buffer();
    EXPECT_TRUE(engine_->status().buffer_waiting);
    EXPECT_EQ(buffer_->created, 0);
    engine_->select_monitor("a");
    EXPECT_EQ(engine_->status().buffer, OutputState::active);

    engine_->set_capture_target(standby_);
    engine_->disarm_buffer();
    engine_->set_capture_target(game_);
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
}

// guards against: losing the clip a person saved just before the game closed
// expected: the buffer isn't stopped before the save has ended, and the clip is reported
// how: go to standby on another thread while the save is held back
TEST_F(ObsEngineStandbyTest, FinishesAClipFirst)
{
    buffer_->answer_save = false;
    engine_->arm_buffer();
    engine_->save_clip();
    std::thread entering{[&] { engine_->set_capture_target(standby_); }};
    ASSERT_TRUE(wait_for([&] { return engine_->status().target == standby_; }));
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(buffer_->stops, 0);
    buffer_->report_saved("clip.mp4");
    entering.join();
    EXPECT_EQ(buffer_->stops, 1);
    ASSERT_TRUE(wait_for([&] { return listener_.clips().size() == 1; }));
}

// guards against: settings changed in standby arming the buffer
// expected: the change is made, and the buffer waits as before
// how: reconfigure in standby
TEST_F(ObsEngineStandbyTest, StaysInStandbyWhenReconfigured)
{
    engine_->arm_buffer();
    engine_->set_capture_target(standby_);
    int changes = 0;
    EXPECT_FALSE(engine_->reconfigure([&] { ++changes; }).restarted);
    EXPECT_EQ(changes, 1);
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
    EXPECT_TRUE(engine_->status().buffer_waiting);
}

// guards against: standby that can't be left by choosing the monitor that was captured before it, or a
// client not hearing that it is captured again
// expected: the monitor ends standby and is told, also when it was the chosen one; so does no target
// how: go to standby and choose the same monitor, then again and end it with no target
TEST_F(ObsEngineStandbyTest, EndsWithTheMonitor)
{
    engine_->set_capture_target(standby_);
    EXPECT_THROW(engine_->select_monitor("z"), EngineError);
    EXPECT_EQ(engine_->status().target, standby_);
    engine_->select_monitor("a");
    EXPECT_EQ(engine_->status().target, std::nullopt);
    engine_->set_capture_target(standby_);
    engine_->set_capture_target(std::nullopt);
    EXPECT_EQ(engine_->status().target, std::nullopt);
    engine_->set_capture_target(game_);
    engine_->set_capture_target(std::nullopt);
    ASSERT_TRUE(wait_for([&] { return listener_.target_changes().size() == 4; }));
    EXPECT_EQ(listener_.target_changes(),
              (std::vector<std::optional<CaptureTarget>>{standby_, std::nullopt, standby_, std::nullopt}));
    EXPECT_EQ(listener_.monitor_changes(), std::vector<std::string>{"a"});
}

// an audio capture that only remembers what it was told, as the engine drives it
class FakeAudioCapture : public sentiment::obs::AudioCapture {
public:
    std::vector<sentiment::core::AudioDevice> devices(sentiment::core::AudioKind) const override
    {
        return {{.id = "a"}};
    }
    std::string current(sentiment::core::AudioKind kind) const override
    {
        return kind == sentiment::core::AudioKind::desktop ? desktop : microphone;
    }
    bool standing_in(sentiment::core::AudioKind kind) const override
    {
        return kind == sentiment::core::AudioKind::microphone;
    }
    bool select(sentiment::core::AudioKind kind, const std::string& id) override
    {
        std::string& chosen = kind == sentiment::core::AudioKind::desktop ? desktop : microphone;
        const bool changed = chosen != id;
        chosen = id;
        return changed;
    }

    std::string desktop = "default";
    std::string microphone = "default";
};

// guards against: the two kinds being swapped, or an event for a choice that changed nothing
// expected: status names each kind's device, and one event per real change, with its kind
// how: switch the microphone of an armed engine twice to the same device
TEST(ObsEngineAudioTest, SwitchesOneKindWithoutTouchingTheOutputs)
{
    auto control = std::make_shared<FakeReplayControl>();
    auto factories = make_fake_output_factories(control);
    factories.audio = std::make_shared<FakeAudioCapture>();
    RecordingListener listener;
    {
        ObsEngine engine{std::move(factories)};
        engine.set_listener(&listener);
        engine.arm_buffer();
        engine.select_audio_device(sentiment::core::AudioKind::microphone, "a");
        engine.select_audio_device(sentiment::core::AudioKind::microphone, "a");

        const auto status = engine.status();
        EXPECT_EQ(status.desktop_audio, "default");
        EXPECT_EQ(status.microphone, "a");
        EXPECT_FALSE(status.desktop_audio_stand_in);
        EXPECT_TRUE(status.microphone_stand_in);
        EXPECT_EQ(status.buffer, OutputState::active);
        EXPECT_EQ(engine.audio_devices(sentiment::core::AudioKind::desktop).size(), 1u);
        EXPECT_EQ(control->created, 1);
    }
    ASSERT_EQ(listener.audio_changes().size(), 1u);
    EXPECT_EQ(listener.audio_changes()[0],
              std::make_pair(sentiment::core::AudioKind::microphone, std::string{"a"}));
}

// guards against: libobs being changed under an output that still uses it, which it refuses or
// crashes on, and a buffer that stays off after a change
// expected: the change runs once with no output alive, the clients see one stop and one start, and
// a buffer that was off stays off
// how: count the outputs alive inside the change, with a slow destroy, armed and then not armed
TEST_F(ObsEngineTest, ReconfiguresWithNoOutputAliveAndArmsTheBufferAgain)
{
    control_->destroy_delay_ms = 50;
    engine_->arm_buffer();
    int alive = -1;
    auto result = engine_->reconfigure([&] { alive = control_->alive; });
    EXPECT_EQ(alive, 0);
    EXPECT_TRUE(result.restarted);
    EXPECT_FALSE(result.refused_for_recording);
    EXPECT_EQ(result.change_problem + result.arm_problem, "");
    EXPECT_EQ(engine_->status().buffer, OutputState::active);
    ASSERT_TRUE(wait_for([&] { return listener_.buffers_armed() == 2; }));
    EXPECT_EQ(listener_.order(), (std::vector<std::string>{"buffer.armed", "buffer.stopped", "buffer.armed"}));

    engine_->disarm_buffer();
    alive = -1;
    result = engine_->reconfigure([&] { alive = control_->alive; });
    EXPECT_EQ(alive, 0);
    EXPECT_FALSE(result.restarted);
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
    EXPECT_EQ(control_->created, 2);
}

// guards against: a changed setting cutting a recording off, or the buffer dropped for a change
// that then isn't made
// expected: while a recording runs or is stopping nothing happens; once its stop is reported the
// change is made, also while its output is still being destroyed
// how: ask in each state, with the stop held back and then a slow destroy
TEST_F(ObsEngineTest, NeverReconfiguresDuringARecording)
{
    recording_->answer_stop = false;
    engine_->arm_buffer();
    engine_->start_recording();
    int changes = 0;
    EXPECT_TRUE(engine_->reconfigure([&] { ++changes; }).refused_for_recording);
    engine_->stop_recording();
    EXPECT_TRUE(engine_->reconfigure([&] { ++changes; }).refused_for_recording);
    EXPECT_EQ(changes, 0);
    EXPECT_EQ(control_->stops, 0);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);

    recording_->destroy_delay_ms = 100;
    recording_->report_stopped(OBS_OUTPUT_SUCCESS);
    ASSERT_TRUE(wait_for([&] { return engine_->status().recording == OutputState::stopped; }));
    int alive = -1;
    EXPECT_TRUE(engine_->reconfigure([&] { alive = recording_->alive; }).restarted);
    EXPECT_EQ(alive, 0);
}

// guards against: an output starting in the middle of a change, on encoders that are being replaced
// expected: a recording asked for meanwhile starts once the change is made
// how: ask from another thread inside the change and look that none was created while it runs
TEST_F(ObsEngineTest, StartsNothingWhileItIsReconfigured)
{
    std::future<void> started;
    int created = -1;
    engine_->reconfigure([&] {
        started = std::async(std::launch::async, [&] { engine_->start_recording(); });
        std::this_thread::sleep_for(100ms);
        created = recording_->created;
    });
    EXPECT_EQ(created, 0);
    ASSERT_EQ(started.wait_for(5s), std::future_status::ready);
    EXPECT_NO_THROW(started.get());
    EXPECT_EQ(engine_->status().recording, OutputState::active);
}

// guards against: a clip lost because a setting was changed right after it was saved
// expected: the buffer is stopped only once the save has ended
// how: hold the clip back, reconfigure from another thread, look that nothing stopped, then report it
TEST_F(ObsEngineTest, FinishesASaveBeforeItReconfigures)
{
    control_->answer_save = false;
    engine_->arm_buffer();
    engine_->save_clip();
    auto done = std::async(std::launch::async, [&] { return engine_->reconfigure([] {}); });
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(control_->stops, 0);
    control_->report_saved("clip.mp4");
    ASSERT_EQ(done.wait_for(5s), std::future_status::ready);
    EXPECT_TRUE(done.get().restarted);
    ASSERT_TRUE(wait_for([&] { return !listener_.clips().empty(); }));
    EXPECT_TRUE(listener_.save_failures().empty());
}

// guards against: a change that fails taking the buffer or every later start with it, or an arm
// that fails being hidden
// expected: each problem is in the result, the buffer runs again after a failed change, and after a
// failed arm the buffer can be armed by hand
// how: throw from the change, then let the start after a change fail
TEST_F(ObsEngineTest, SaysWhatWentWrongWhileReconfiguring)
{
    engine_->arm_buffer();
    auto result = engine_->reconfigure([] { throw std::runtime_error{"no such size"}; });
    EXPECT_EQ(result.change_problem, "no such size");
    EXPECT_TRUE(result.restarted);
    EXPECT_EQ(engine_->status().buffer, OutputState::active);

    result = engine_->reconfigure([&] { control_->failing_starts = 1; });
    EXPECT_FALSE(result.restarted);
    EXPECT_EQ(result.change_problem, "");
    EXPECT_NE(result.arm_problem, "");
    EXPECT_EQ(engine_->status().buffer, OutputState::stopped);
    EXPECT_NO_THROW(engine_->arm_buffer());
}

// guards against: clips saved in one folder and listed from another, a folder change that drops the
// footage, or one that is forgotten when the buffer is armed again
// expected: the running output and the next one get the folder, and the list is that folder's
// how: change the folder of an armed engine, list it, and arm anew with what the output was told cleared
TEST_F(ObsEngineTest, SavesAndListsClipsInAChangedFolder)
{
    sentiment::test::write_test_mp4(directory_.path() / "clip.mp4", 1000, 7000);
    engine_->arm_buffer();
    engine_->set_clip_directory(directory_.path());
    const auto told = [&] {
        const std::lock_guard lock{control_->mutex};
        return std::exchange(control_->clip_directory, {});
    };
    EXPECT_EQ(told(), directory_.path());
    EXPECT_EQ(engine_->clips(10, 0).total, 1u);
    EXPECT_EQ(control_->created, 1);

    engine_->disarm_buffer();
    engine_->arm_buffer();
    EXPECT_EQ(told(), directory_.path());
}

TEST_F(ObsEngineTest, WritesTheNextRecordingInAChangedFolder)
{
    const auto folder = directory_.path() / "other";
    engine_->set_recordings_directory(folder);
    EXPECT_EQ(engine_->start_recording().path.parent_path(), folder);
}

TEST(ObsEngineAudioTest, RefusesToSwitchWithNoAudioToChoose)
{
    ObsEngine engine{make_fake_output_factories(std::make_shared<FakeReplayControl>())};
    EXPECT_TRUE(engine.audio_devices(sentiment::core::AudioKind::desktop).empty());
    try {
        engine.select_audio_device(sentiment::core::AudioKind::desktop, "default");
        FAIL() << "expected a refusal";
    } catch (const EngineError& error) {
        EXPECT_EQ(error.code(), EngineErrc::audio_not_switchable);
    }
}

TEST(ObsEngineMonitorTest, RefusesToSwitchWithNoScreenToChoose)
{
    ObsEngine engine{make_fake_output_factories(std::make_shared<FakeReplayControl>())};
    EXPECT_TRUE(engine.monitors().empty());
    EXPECT_EQ(engine.status().monitor, "");
    try {
        engine.select_monitor("a");
        FAIL() << "expected a refusal";
    } catch (const EngineError& error) {
        EXPECT_EQ(error.code(), EngineErrc::monitor_not_switchable);
    }
}

} // namespace

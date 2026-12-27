// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/overlay_state.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <string>

namespace json = boost::json;

namespace {

using namespace std::chrono_literals;
using sentiment::overlay::Badge;
using sentiment::overlay::Clock;
using sentiment::overlay::Dot;
using sentiment::overlay::OverlayState;

// a made-up moment and moments after it, so no test waits for a real clock
const Clock::time_point kStart{1000s};

// the status engine.status answers
json::value status(const char* buffer, const char* recording)
{
    return json::parse(std::string{R"({"buffer": ")"} + buffer + R"(", "recording": ")" + recording +
                       R"(", "saving_clip": false})");
}

// a notification as the engine pushes it
json::value event(const char* method, const char* params = "{}")
{
    return json::parse(std::string{R"({"jsonrpc": "2.0", "method": ")"} + method + R"(", "params": )" + params + "}");
}

} // namespace

TEST(OverlayStateTest, DrawsNothingUntilTheEngineIsReached)
{
    OverlayState state;
    EXPECT_EQ(state.badge(kStart), Badge{});
}

TEST(OverlayStateTest, ShowsWhatTheStatusSaysIsRunning)
{
    OverlayState state;
    state.on_connected(status("active", "stopped"));
    EXPECT_EQ(state.badge(kStart).dot, Dot::armed);

    state.on_connected(status("stopped", "stopped"));
    EXPECT_EQ(state.badge(kStart).dot, Dot::paused);

    state.on_connected(status("active", "active"));
    EXPECT_EQ(state.badge(kStart).dot, Dot::recording);
}

// guards against: an indicator that disagrees with the engine, so the user thinks clips are being
// buffered when they aren't (or the other way round)
// expected: each start and stop event moves the indicator, and a recording shows over an armed buffer
// how: connect to a stopped engine and feed it the events in turn
TEST(OverlayStateTest, FollowsTheStartAndStopEvents)
{
    OverlayState state;
    state.on_connected(status("stopped", "stopped"));

    state.on_event(event("buffer.armed"), kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::armed);

    state.on_event(event("recording.started", R"({"path": "C:\\r.mp4"})"), kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::recording);

    state.on_event(event("recording.stopped", R"({"path": "C:\\r.mp4", "duration_ms": 5000, "reason": "requested"})"),
                   kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::armed);

    state.on_event(event("buffer.stopped", R"({"reason": "requested"})"), kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::paused);
}

TEST(OverlayStateTest, QuietModeDrawsTheDotOnlyWhileRecording)
{
    OverlayState state{false};
    state.on_connected(status("stopped", "stopped"));
    EXPECT_EQ(state.badge(kStart).dot, Dot::none);

    state.on_connected(status("active", "stopped"));
    EXPECT_EQ(state.badge(kStart).dot, Dot::none);

    state.on_event(event("recording.started"), kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::recording);
}

// the clock is passed in, so both halves of a flash are checked without waiting
TEST(OverlayStateTest, FlashesTheDotOnceASecondWhileRecording)
{
    OverlayState state;
    state.on_connected(status("active", "active"));
    EXPECT_TRUE(state.badge(kStart).dot_lit);
    EXPECT_TRUE(state.badge(kStart + 499ms).dot_lit);
    EXPECT_FALSE(state.badge(kStart + 500ms).dot_lit);
    EXPECT_FALSE(state.badge(kStart + 999ms).dot_lit);
    EXPECT_TRUE(state.badge(kStart + 1s).dot_lit);
    EXPECT_EQ(state.badge(kStart + 500ms).dot, Dot::recording);
}

// a steady dot is what tells clipping and paused apart from recording
TEST(OverlayStateTest, KeepsTheDotSteadyWhileClippingOrPaused)
{
    OverlayState state;
    for (const char* buffer : {"active", "stopped"}) {
        state.on_connected(status(buffer, "stopped"));
        EXPECT_TRUE(state.badge(kStart + 500ms).dot_lit) << buffer;
    }
}

// guards against: a notice that never goes away or vanishes at once, and one that hides a newer one
// expected: a saved clip shows its length for 4 seconds; a failure stays 8; a newer notice replaces
// the one on the screen
// how: pass times just before and at the end of each notice's life
TEST(OverlayStateTest, ShowsANoticeForAFewSecondsAndTheNewestReplacesTheOlder)
{
    OverlayState state;
    state.on_connected(status("active", "stopped"));

    state.on_event(event("clip.saved", R"({"path": "C:\\c.mp4", "duration_ms": 29600})"), kStart);
    ASSERT_TRUE(state.badge(kStart).notice);
    EXPECT_EQ(state.badge(kStart).notice->text, "Clip saved (30 s)");
    EXPECT_FALSE(state.badge(kStart).notice->failure);
    EXPECT_TRUE(state.badge(kStart + 3999ms).notice);
    EXPECT_FALSE(state.badge(kStart + 4s).notice);

    state.on_event(event("clip.save_failed", R"({"reason": "write_failed"})"), kStart + 10s);
    ASSERT_TRUE(state.badge(kStart + 10s).notice);
    EXPECT_TRUE(state.badge(kStart + 10s).notice->failure);
    EXPECT_TRUE(state.badge(kStart + 17999ms).notice);
    EXPECT_FALSE(state.badge(kStart + 18s).notice);

    state.on_event(event("clip.saved", R"({"duration_ms": 0})"), kStart + 20s);
    EXPECT_EQ(state.badge(kStart + 20s).notice->text, "Clip saved");
}

// guards against: a failure that goes by unseen, so the user finds out when the clip they wanted
// isn't there
// expected: an output that stops by itself, a recording that ends badly and a clip that couldn't be
// written each raise a failure notice that says why; a stop the user asked for raises none
// how: feed each of them and read the notice
TEST(OverlayStateTest, TellsTheUserAboutFailuresButNotAboutStopsTheyAskedFor)
{
    OverlayState state;
    state.on_connected(status("active", "active"));

    state.on_event(event("buffer.stopped", R"({"reason": "requested"})"), kStart);
    EXPECT_FALSE(state.badge(kStart).notice);

    state.on_event(event("buffer.stopped", R"({"reason": "encoder_failed"})"), kStart);
    ASSERT_TRUE(state.badge(kStart).notice);
    EXPECT_TRUE(state.badge(kStart).notice->failure);
    EXPECT_NE(state.badge(kStart).notice->text.find("encoder failed"), std::string::npos);

    state.on_event(event("recording.stopped", R"({"path": "C:\\r.mp4", "duration_ms": 0, "reason": "disk_full"})"),
                   kStart);
    EXPECT_TRUE(state.badge(kStart).notice->failure);
    EXPECT_NE(state.badge(kStart).notice->text.find("disk is full"), std::string::npos);

    state.on_event(event("recording.stopped", R"({"path": "C:\\r.mp4", "duration_ms": 10, "reason": "requested"})"),
                   kStart + 1s);
    EXPECT_EQ(state.badge(kStart + 1s).notice->text, "Recording saved");
    EXPECT_FALSE(state.badge(kStart + 1s).notice->failure);
}

// guards against: a mark left on the screen for an engine that is gone, or lost after it returns
// expected: nothing is drawn while disconnected, and a reconnect shows the engine's current state
// how: disconnect with a recording and a notice, then reconnect to an idle engine
TEST(OverlayStateTest, DrawsNothingWhileTheEngineIsAwayAndRecoversWhenItReturns)
{
    OverlayState state;
    state.on_connected(status("active", "active"));
    state.on_event(event("clip.saved", R"({"duration_ms": 1000})"), kStart);

    state.on_disconnected();
    EXPECT_EQ(state.badge(kStart), Badge{});
    // an event still queued from the old connection doesn't bring a mark back
    state.on_event(event("buffer.armed"), kStart);
    EXPECT_EQ(state.badge(kStart), Badge{});

    state.on_connected(status("stopped", "stopped"));
    EXPECT_EQ(state.badge(kStart).dot, Dot::paused);
    EXPECT_FALSE(state.badge(kStart).notice);
    state.on_event(event("buffer.armed"), kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::armed);
}

// guards against: a newer engine's events, or a damaged message, crashing or confusing the overlay
// expected: events it doesn't know and malformed notifications change nothing
// how: feed unknown methods, missing params, wrong types and non-objects
TEST(OverlayStateTest, IgnoresWhatItDoesNotUnderstand)
{
    OverlayState state;
    state.on_connected(status("active", "stopped"));
    const Badge before = state.badge(kStart);

    state.on_event(event("future.event"), kStart);
    state.on_event(json::parse(R"({"method": 5})"), kStart);
    state.on_event(json::parse("[1, 2]"), kStart);
    state.on_event(json::parse(R"("text")"), kStart);

    EXPECT_EQ(state.badge(kStart), before);
}

// a stop whose reason is missing or not text still turns the dot off and says so, since the engine
// did stop
TEST(OverlayStateTest, ReportsAStopWithAnUnreadableReasonAsAFailure)
{
    OverlayState state;
    state.on_connected(status("active", "stopped"));
    state.on_event(event("buffer.stopped", R"({"reason": 7})"), kStart);
    EXPECT_EQ(state.badge(kStart).dot, Dot::paused);
    ASSERT_TRUE(state.badge(kStart).notice);
    EXPECT_TRUE(state.badge(kStart).notice->failure);
}

// guards against: the indicator sitting on a screen that isn't being recorded
// expected: the monitor comes from the status and each change; an engine without one gives none
// how: connect, change, disconnect, and connect to an engine that sends no monitor
TEST(OverlayStateTest, KnowsWhichMonitorIsCaptured)
{
    OverlayState state;
    state.on_connected(json::parse(R"({"buffer": "active", "recording": "stopped", "monitor": "a"})"));
    EXPECT_EQ(state.captured_monitor(), "a");
    state.on_event(event("monitor.changed", R"({"id": "b"})"), kStart);
    EXPECT_EQ(state.captured_monitor(), "b");
    state.on_disconnected();
    EXPECT_EQ(state.captured_monitor(), "");
    state.on_connected(status("active", "stopped"));
    EXPECT_EQ(state.captured_monitor(), "");
}

// guards against: no sign that the hotkey did anything while the file is written, or a "saving"
// notice that stays after the save has ended
// expected: it shows from clip.saving, with no time limit, over an older notice, until the saved
// or failed event replaces it
// how: run two saves, one ending each way, and look long after each step
TEST(OverlayStateTest, ShowsThatAClipIsBeingSavedUntilTheSaveEnds)
{
    OverlayState state;
    state.on_connected(status("active", "stopped"));
    state.on_event(event("clip.saving"), kStart);
    ASSERT_TRUE(state.badge(kStart + 60s).notice);
    EXPECT_EQ(state.badge(kStart + 60s).notice->text, "Saving clip...");
    EXPECT_FALSE(state.badge(kStart).notice->failure);

    state.on_event(event("clip.saved", R"({"duration_ms": 30000})"), kStart);
    EXPECT_EQ(state.badge(kStart).notice->text, "Clip saved (30 s)");
    EXPECT_FALSE(state.badge(kStart + 60s).notice);

    state.on_event(event("clip.saving"), kStart + 1s);
    EXPECT_EQ(state.badge(kStart + 1s).notice->text, "Saving clip...");
    state.on_event(event("clip.save_failed", R"({"reason": "timed_out"})"), kStart + 2s);
    EXPECT_TRUE(state.badge(kStart + 2s).notice->failure);
    EXPECT_FALSE(state.badge(kStart + 60s).notice);
}

TEST(OverlayStateTest, ShowsASaveThatWasRunningWhenItConnected)
{
    OverlayState state;
    state.on_connected(json::parse(R"({"buffer": "active", "recording": "stopped", "saving_clip": true})"));
    ASSERT_TRUE(state.badge(kStart).notice);
    EXPECT_EQ(state.badge(kStart).notice->text, "Saving clip...");

    state.on_disconnected();
    state.on_connected(status("active", "stopped"));
    EXPECT_FALSE(state.badge(kStart).notice);
}

// guards against: the start animation replaying on every refresh, or when clipping is paused and
// resumed, or not playing for an engine that starts paused
// expected: once each time an engine is reached, whatever the buffer does before or after
// how: take the cue after each step, for an engine that is clipping and for one that is paused
TEST(OverlayStateTest, SaysOnceThatTheEngineWasReached)
{
    for (const char* buffer : {"active", "stopped"}) {
        SCOPED_TRACE(buffer);
        OverlayState state;
        EXPECT_FALSE(state.take_engine_reached());
        state.on_connected(status(buffer, "stopped"));
        EXPECT_TRUE(state.take_engine_reached());
        EXPECT_FALSE(state.take_engine_reached());

        state.on_event(event("buffer.armed"), kStart);
        EXPECT_FALSE(state.take_engine_reached());
        state.on_event(event("buffer.stopped", R"({"reason": "requested"})"), kStart);
        EXPECT_FALSE(state.take_engine_reached());
        state.on_event(event("buffer.armed"), kStart);
        EXPECT_FALSE(state.take_engine_reached());

        state.on_disconnected();
        EXPECT_FALSE(state.take_engine_reached());
        state.on_connected(status(buffer, "stopped"));
        EXPECT_TRUE(state.take_engine_reached());
    }
}

// guards against: a start animation for an engine that has already gone again
TEST(OverlayStateTest, ForgetsThatAnEngineWasReachedOnceItIsGone)
{
    OverlayState state;
    state.on_connected(status("active", "stopped"));
    state.on_disconnected();
    EXPECT_FALSE(state.take_engine_reached());
}

// guards against: an exit animation for an engine that was never reached, or one that repeats
// expected: once when a reached engine goes, never before one was reached
// how: disconnect before and after connecting, and take the cue twice
TEST(OverlayStateTest, SaysOnceThatTheEngineLeft)
{
    OverlayState state;
    state.on_disconnected();
    EXPECT_FALSE(state.take_engine_left());
    state.on_connected(status("active", "stopped"));
    EXPECT_TRUE(state.connected());
    EXPECT_FALSE(state.take_engine_left());
    state.on_disconnected();
    EXPECT_FALSE(state.connected());
    EXPECT_TRUE(state.take_engine_left());
    EXPECT_FALSE(state.take_engine_left());
    state.on_disconnected();
    EXPECT_FALSE(state.take_engine_left());
}

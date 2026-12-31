// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/event_publisher.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace json = boost::json;

namespace {

using namespace std::chrono_literals;
using sentiment::core::EncoderBehindCause;
using sentiment::core::SaveFailure;
using sentiment::core::StopReason;

// a publisher whose notifications are collected
class EventPublisherTest : public ::testing::Test {
protected:
    // the notification sent at this position, parsed
    json::value sent(std::size_t index) const { return json::parse(messages_.at(index)); }

    std::vector<std::string> messages_;
    sentiment::ipc::EventPublisher publisher_{
        [this](std::string message) { messages_.push_back(std::move(message)); }};
};

} // namespace

// guards against: an event of a start overtaking the start's reply, or a hold that keeps back what
// has nothing to do with the start, loses an event or never ends
// expected: a hold lets events through until a start event, keeps that one and all behind it, and
// release sends them in order; afterwards events go straight out again
// how: report events around a hold and compare what was sent at each step
TEST_F(EventPublisherTest, AHoldKeepsTheStartEventAndWhatFollowsUntilReleased)
{
    publisher_.hold_from_start();
    publisher_.on_clip_save_started();
    ASSERT_EQ(messages_.size(), 1u);

    publisher_.on_recording_started({"C:\\Videos\\r.mp4", 0ms});
    publisher_.on_recording_stopped({"C:\\Videos\\r.mp4", 0ms}, StopReason::disk_full);
    EXPECT_EQ(messages_.size(), 1u);

    publisher_.release();
    ASSERT_EQ(messages_.size(), 3u);
    EXPECT_EQ(sent(1).at("method"), "recording.started");
    EXPECT_EQ(sent(2).at("method"), "recording.stopped");

    publisher_.on_buffer_armed();
    EXPECT_EQ(messages_.size(), 4u);
}

TEST_F(EventPublisherTest, AFullHoldKeepsEveryEventUntilReleased)
{
    publisher_.hold();
    publisher_.on_buffer_stopped(StopReason::requested);
    publisher_.on_buffer_armed();
    EXPECT_TRUE(messages_.empty());
    publisher_.release();
    ASSERT_EQ(messages_.size(), 2u);
    EXPECT_EQ(sent(0).at("method"), "buffer.stopped");
    EXPECT_EQ(sent(1).at("method"), "buffer.armed");
    publisher_.on_clip_save_started();
    EXPECT_EQ(messages_.size(), 3u);
}

TEST_F(EventPublisherTest, SendsWhatBecameOfChangedSettings)
{
    publisher_.on_settings_applied({.applied = {"fps"}, .waiting = {}, .needs_restart = {"missing_video"},
                                    .problems = {{"save_sound", "no"}, {"", "off"}}, .buffer_restarted = true});
    EXPECT_EQ(sent(0), json::parse(R"({"jsonrpc": "2.0", "method": "settings.applied", "params": {
        "applied": ["fps"], "waiting": [], "needs_restart": ["missing_video"],
        "problems": [{"key": "save_sound", "problem": "no"}, {"key": null, "problem": "off"}],
        "buffer_restarted": true}})"));
}

TEST_F(EventPublisherTest, AClipOutcomeIsPendingUntilItWasSent)
{
    EXPECT_FALSE(publisher_.clip_outcome_pending());
    publisher_.on_clip_save_started();
    EXPECT_TRUE(publisher_.clip_outcome_pending());
    publisher_.on_clip_saved({"C:\\Videos\\clip.mp4", 30000ms});
    EXPECT_FALSE(publisher_.clip_outcome_pending());

    publisher_.on_clip_save_started();
    publisher_.on_clip_save_failed(SaveFailure::write_failed);
    EXPECT_FALSE(publisher_.clip_outcome_pending());
}

// guards against: an event reaching clients under another name, or with params that differ from
// docs/protocol.md, which every client is written against
// expected: each event is a notification (no id) with exactly the documented method and params
// how: report each event and compare the whole notification
TEST_F(EventPublisherTest, SendsEachEventAsTheDocumentedNotification)
{
    publisher_.on_buffer_armed();
    publisher_.on_recording_started({"C:\\Videos\\r.mp4", 0ms});
    publisher_.on_clip_saved({"C:\\Videos\\clip.mp4", 30000ms});
    publisher_.on_clip_save_failed(SaveFailure::timed_out);
    publisher_.on_buffer_stopped(StopReason::encoder_failed);
    publisher_.on_recording_stopped({"C:\\Videos\\r.mp4", 120000ms}, StopReason::requested);
    publisher_.on_encoder_behind_changed(EncoderBehindCause::pc_busy);
    publisher_.on_clip_save_failed(SaveFailure::encoder_behind);
    publisher_.on_encoder_behind_changed(EncoderBehindCause::settings_too_high);
    publisher_.on_clip_save_failed(SaveFailure::pc_busy);
    publisher_.on_encoder_behind_changed(std::nullopt);

    ASSERT_EQ(messages_.size(), 11u);
    EXPECT_EQ(sent(0), json::parse(R"({"jsonrpc": "2.0", "method": "buffer.armed", "params": {}})"));
    EXPECT_EQ(sent(1), json::parse(R"({"jsonrpc": "2.0", "method": "recording.started",
        "params": {"path": "C:\\Videos\\r.mp4"}})"));
    EXPECT_EQ(sent(2), json::parse(R"({"jsonrpc": "2.0", "method": "clip.saved",
        "params": {"path": "C:\\Videos\\clip.mp4", "duration_ms": 30000}})"));
    EXPECT_EQ(sent(3), json::parse(R"({"jsonrpc": "2.0", "method": "clip.save_failed",
        "params": {"reason": "timed_out"}})"));
    EXPECT_EQ(sent(4), json::parse(R"({"jsonrpc": "2.0", "method": "buffer.stopped",
        "params": {"reason": "encoder_failed"}})"));
    EXPECT_EQ(sent(5), json::parse(R"({"jsonrpc": "2.0", "method": "recording.stopped",
        "params": {"path": "C:\\Videos\\r.mp4", "duration_ms": 120000, "reason": "requested"}})"));
    EXPECT_EQ(sent(6), json::parse(R"({"jsonrpc": "2.0", "method": "encoder.behind",
        "params": {"behind": true, "cause": "pc_busy"}})"));
    EXPECT_EQ(sent(7), json::parse(R"({"jsonrpc": "2.0", "method": "clip.save_failed",
        "params": {"reason": "encoder_behind", "cause": "settings_too_high"}})"));
    EXPECT_EQ(sent(8), json::parse(R"({"jsonrpc": "2.0", "method": "encoder.behind",
        "params": {"behind": true, "cause": "settings_too_high"}})"));
    EXPECT_EQ(sent(9), json::parse(R"({"jsonrpc": "2.0", "method": "clip.save_failed",
        "params": {"reason": "encoder_behind", "cause": "pc_busy"}})"));
    EXPECT_EQ(sent(10), json::parse(R"({"jsonrpc": "2.0", "method": "encoder.behind", "params": {"behind": false}})"));
}

// guards against: a reason that has no name on the wire, so clients get a blank or wrong one
// expected: every reason and failure has the name docs/protocol.md lists
// how: report each value and read the name back
TEST_F(EventPublisherTest, NamesEveryStopReasonAndSaveFailure)
{
    const StopReason reasons[] = {StopReason::requested,      StopReason::bad_path,    StopReason::disk_full,
                                  StopReason::encoder_failed, StopReason::unsupported, StopReason::timed_out,
                                  StopReason::unknown};
    const char* names[] = {"requested", "bad_path", "disk_full", "encoder_failed",
                           "unsupported", "timed_out", "unknown"};
    for (std::size_t i = 0; i < std::size(reasons); ++i) {
        publisher_.on_buffer_stopped(reasons[i]);
        EXPECT_EQ(sent(i).at("params").at("reason"), names[i]);
    }

    publisher_.on_clip_save_failed(SaveFailure::write_failed);
    EXPECT_EQ(sent(std::size(reasons)).at("params").at("reason"), "write_failed");
}

TEST_F(EventPublisherTest, SendsTheAudioDeviceThatIsNowCaptured)
{
    publisher_.on_audio_device_changed(sentiment::core::AudioKind::desktop, "a");
    publisher_.on_audio_device_changed(sentiment::core::AudioKind::microphone, "");
    EXPECT_EQ(sent(0).at("method"), "audio.changed");
    EXPECT_EQ(sent(0).at("params"), json::parse(R"({"kind": "desktop", "id": "a"})"));
    EXPECT_EQ(sent(1).at("params"), json::parse(R"({"kind": "microphone", "id": ""})"));
}

TEST_F(EventPublisherTest, SendsThatAClipIsBeingSaved)
{
    publisher_.on_clip_save_started();
    EXPECT_EQ(sent(0), json::parse(R"({"jsonrpc": "2.0", "method": "clip.saving", "params": {}})"));
}

TEST_F(EventPublisherTest, SendsPathsAsUtf8)
{
    publisher_.on_clip_saved({u8"C:\\Videos\\cl\u00efp.mp4", 1ms});
    EXPECT_EQ(sent(0).at("params").at("path"), "C:\\Videos\\cl\xC3\xAF"
                                               "p.mp4");
}

TEST_F(EventPublisherTest, SendsTheMonitorThatIsNowCaptured)
{
    publisher_.on_monitor_changed("a");
    EXPECT_EQ(sent(0), json::parse(R"({"jsonrpc": "2.0", "method": "monitor.changed", "params": {"id": "a"}})"));
}

TEST_F(EventPublisherTest, SendsThatStandbyBeganAndWhatEndedIt)
{
    using sentiment::core::CaptureTarget;
    publisher_.on_capture_target_changed(CaptureTarget{.kind = CaptureTarget::Kind::standby});
    EXPECT_EQ(sent(0).at("method"), "capture.target_changed");
    EXPECT_EQ(sent(0).at("params"), json::parse(R"({"target": {"kind": "standby"}})"));
    publisher_.on_capture_target_changed(
        CaptureTarget{CaptureTarget::Kind::game, "Hades II", 4000000000u, 18446744073709551615ull});
    EXPECT_EQ(sent(1).at("params"), json::parse(R"({"target": {"kind": "game", "name": "Hades II", "pid": 4000000000,
        "window": "18446744073709551615"}})"));
    publisher_.on_capture_target_changed(std::nullopt);
    EXPECT_EQ(sent(2).at("params"), json::parse(R"({"target": null})"));
}

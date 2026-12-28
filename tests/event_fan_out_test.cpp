// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/event_fan_out.hpp"
#include "recording_listener.hpp"

#include <gtest/gtest.h>

#include <algorithm>

#include <chrono>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::core::EventFanOut;
using sentiment::core::SaveFailure;
using sentiment::core::StopReason;
using sentiment::test::RecordingListener;

} // namespace

// guards against: an event reaching only some of the listeners, so the console shows a clip that
// no client hears about (or the other way round)
// expected: every listener gets every kind of event, with its values
// how: fan out to two recording listeners, report each event once, compare what both kept
TEST(EventFanOutTest, PassesEveryEventToEveryListener)
{
    RecordingListener first;
    RecordingListener second;
    EventFanOut fan_out{{&first, &second}};
    const sentiment::core::CaptureTarget standby{.kind = sentiment::core::CaptureTarget::Kind::standby};

    fan_out.on_buffer_armed();
    fan_out.on_recording_started({"r.mp4", 0ms});
    fan_out.on_capture_target_changed(standby);
    fan_out.on_audio_device_changed(sentiment::core::AudioKind::microphone, "mic");
    fan_out.on_encoder_behind_changed(sentiment::core::EncoderBehindCause::pc_busy);
    fan_out.on_clip_save_started();
    fan_out.on_clip_saved({"clip.mp4", 5000ms});
    fan_out.on_clip_save_failed(SaveFailure::timed_out);
    fan_out.on_buffer_stopped(StopReason::disk_full);
    fan_out.on_recording_stopped({"r.mp4", 7000ms}, StopReason::unknown);

    for (const RecordingListener* listener : {&first, &second}) {
        EXPECT_EQ(listener->buffers_armed(), 1);
        ASSERT_EQ(listener->recordings_started().size(), 1u);
        EXPECT_EQ(listener->recordings_started()[0].path, "r.mp4");
        ASSERT_EQ(listener->clips().size(), 1u);
        EXPECT_EQ(listener->clips()[0].path, "clip.mp4");
        EXPECT_EQ(listener->clips()[0].duration, 5000ms);
        EXPECT_EQ(listener->save_failures(), std::vector{SaveFailure::timed_out});
        EXPECT_EQ(listener->buffer_stops(), std::vector{StopReason::disk_full});
        ASSERT_EQ(listener->recordings().size(), 1u);
        EXPECT_EQ(listener->recordings()[0].first.path, "r.mp4");
        EXPECT_EQ(listener->recordings()[0].second, StopReason::unknown);
        EXPECT_NE(std::ranges::count(listener->order(), "clip.saving"), 0);
        ASSERT_EQ(listener->target_changes().size(), 1u);
        EXPECT_EQ(listener->target_changes()[0], standby);
        EXPECT_EQ(listener->encoder_changes(),
                  std::vector{std::optional{sentiment::core::EncoderBehindCause::pc_busy}});
        ASSERT_EQ(listener->audio_changes().size(), 1u);
        EXPECT_EQ(listener->audio_changes()[0].second, "mic");
    }
}

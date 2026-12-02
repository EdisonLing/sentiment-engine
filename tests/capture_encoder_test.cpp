// SPDX-License-Identifier: GPL-2.0-or-later

#include "log_capture.hpp"
#include "obs/capture_sources.hpp"
#include "obs/encoder_set.hpp"
#include "obs/obs_context.hpp"

#include <gtest/gtest.h>
#include <obs.h>
#include <util/bmem.h>

#include <windows.h>

#include <stdexcept>
#include <string>

using sentiment::obs::CaptureSettings;
using sentiment::obs::CaptureSources;
using sentiment::obs::EncoderSet;
using sentiment::obs::EncoderSettings;
using sentiment::obs::EncoderVendor;
using sentiment::obs::MissingVideo;
using sentiment::obs::ObsContext;
using sentiment::obs::VideoSettings;
using sentiment::test::LogCapture;

namespace {

// a monitor index no machine has, so the monitor is missing wherever the test runs
constexpr std::size_t kMissingMonitor = 99;

// whether a libobs output channel has a source on it
bool channel_has_source(std::uint32_t channel)
{
    obs_source_t* source = obs_get_output_source(channel);
    const bool present = source != nullptr;
    obs_source_release(source);
    return present;
}

} // namespace

TEST(CaptureSourcesTest, CapturesAMonitorAndPutsSourcesOnTheChannels)
{
    const ObsContext context{VideoSettings{}};
    const CaptureSources sources{context, CaptureSettings{}};
    EXPECT_TRUE(sources.has_video());
    EXPECT_TRUE(channel_has_source(0));
    EXPECT_TRUE(channel_has_source(1));
    EXPECT_TRUE(channel_has_source(2));
}

TEST(CaptureSourcesTest, TakesTheSourcesOffTheChannelsWhenDestroyed)
{
    const ObsContext context{VideoSettings{}};
    { const CaptureSources sources{context, CaptureSettings{}}; }
    EXPECT_FALSE(channel_has_source(0));
    EXPECT_FALSE(channel_has_source(1));
    EXPECT_FALSE(channel_has_source(2));
}

TEST(CaptureSourcesTest, LeavesOutTheMicrophoneWhenNoDeviceIsGiven)
{
    const ObsContext context{VideoSettings{}};
    CaptureSettings settings;
    settings.microphone_device_id.clear();
    const CaptureSources sources{context, settings};
    EXPECT_TRUE(channel_has_source(1));
    EXPECT_FALSE(channel_has_source(2));
}

// guards against: an engine that starts without a screen to capture and later hands the user
// clips with nothing in them. failing at startup is the default, so it can't happen unasked
// expected: a missing monitor throws, naming the monitor, and leaves nothing on the channels
// how: ask for a monitor index no machine has
TEST(CaptureSourcesTest, FailsWhenTheMonitorIsMissingByDefault)
{
    const ObsContext context{VideoSettings{}};
    CaptureSettings settings;
    settings.monitor_index = kMissingMonitor;
    try {
        const CaptureSources sources{context, settings};
        FAIL() << "expected an exception";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string{error.what()}.find("monitor 99"), std::string::npos) << error.what();
    }
    EXPECT_FALSE(channel_has_source(1));
}

// guards against: the black video setting silently doing nothing or failing, which would leave
// users who chose it without recordings; and doing it without a trace in the log
// expected: no exception, no video, the audio still captured, and a log line that says why
// how: ask for a missing monitor with black_video allowed
TEST(CaptureSourcesTest, KeepsGoingWithBlackVideoWhenAllowed)
{
    LogCapture log;
    const ObsContext context{VideoSettings{}, log.handler()};
    CaptureSettings settings;
    settings.monitor_index = kMissingMonitor;
    settings.missing_video = MissingVideo::black_video;
    const CaptureSources sources{context, settings};
    EXPECT_FALSE(sources.has_video());
    EXPECT_FALSE(channel_has_source(0));
    EXPECT_TRUE(channel_has_source(1));
    EXPECT_TRUE(log.contains("recording black video"));
}

// guards against: sources leaking past shutdown (see ObsContextTest.ShutdownLeavesNothingBehind)
// expected: no "were remaining" line and libobs's allocation count back where it started
// how: create and destroy sources, once with a monitor and once with black video
TEST(CaptureSourcesTest, LeavesNothingBehind)
{
    const long allocations_before = bnum_allocs();
    LogCapture log;
    {
        const ObsContext context{VideoSettings{}, log.handler()};
        { const CaptureSources with_monitor{context, CaptureSettings{}}; }
        CaptureSettings settings;
        settings.monitor_index = kMissingMonitor;
        settings.missing_video = MissingVideo::black_video;
        const CaptureSources black{context, settings};
    }
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

// XXX(shutdown-destroy-queue-order): tests the workaround; once OBS fixes obs_shutdown it stays as a plain check
// guards against: a released monitor source not being fully destroyed before libobs shuts down.
// monitor_capture queues its cleanup on the graphics thread without waiting, and obs_shutdown
// waits for the graphics thread before the destruction thread, so the cleanup can arrive too late
// to run; that leaks the capture and leaves libobs-winrt loaded. ObsContext waits for it before
// shutting libobs down
// expected: after everything is destroyed, libobs-winrt is no longer loaded in the process
// how: stall libobs's destruction thread for 300 ms just before the monitor source is released,
// which makes the late arrival certain instead of a race, then ask Windows for the library
TEST(CaptureSourcesTest, LeavesNoCaptureLibraryLoaded)
{
    {
        const ObsContext context{VideoSettings{}};
        const CaptureSources sources{context, CaptureSettings{}};
        ASSERT_TRUE(sources.has_video());
        obs_queue_task(OBS_TASK_DESTROY, [](void*) { Sleep(300); }, nullptr, false);
    }
    EXPECT_EQ(GetModuleHandleA("libobs-winrt.dll"), nullptr);
}

TEST(EncoderSetTest, CreatesAnH264VideoEncoderAndAnAudioEncoder)
{
    const ObsContext context{VideoSettings{}};
    const EncoderSet encoders{context};
    EXPECT_NE(encoders.video(), nullptr);
    EXPECT_NE(encoders.audio(), nullptr);
    const std::string id{encoders.video_encoder_id()};
    EXPECT_TRUE(id == "obs_nvenc_h264_tex" || id == "h264_texture_amf" || id == "obs_qsv11_v2" || id == "obs_x264")
        << id;
    EXPECT_STREQ(obs_encoder_get_codec(encoders.video()), "h264");
    EXPECT_STREQ(obs_encoder_get_codec(encoders.audio()), "aac");
}

// guards against: a start failure with a hardware encoder (no free encoder session, say) having
// nothing to fall back to, so the user gets no recording on a PC that can record with x264
// expected: stepping down ends at x264, always works, and then reports that nothing is left while
// keeping the working encoder
// how: step down until it refuses, then once more
TEST(EncoderSetTest, SteppingDownEndsAtSoftwareAndStaysThere)
{
    const ObsContext context{VideoSettings{}};
    EncoderSet encoders{context};
    int steps = 0;
    while (encoders.use_next_video_encoder()) {
        ASSERT_LT(++steps, 4);
        ASSERT_NE(encoders.video(), nullptr);
    }
    EXPECT_EQ(encoders.video_encoder_id(), "obs_x264");
    EXPECT_NE(encoders.video(), nullptr);
    EXPECT_FALSE(encoders.use_next_video_encoder());
    EXPECT_EQ(encoders.video_encoder_id(), "obs_x264");
}

// guards against: disabling every hardware vendor still leaving a hardware encoder in use
// expected: the video encoder is x264, with nothing to step down to
// how: create the set with all three vendors disabled
TEST(EncoderSetTest, UsesSoftwareWhenEveryHardwareVendorIsDisabled)
{
    const ObsContext context{VideoSettings{}};
    EncoderSettings settings;
    settings.disabled_vendors = {EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};
    EncoderSet encoders{context, settings};
    EXPECT_EQ(encoders.video_encoder_id(), "obs_x264");
    EXPECT_FALSE(encoders.use_next_video_encoder());
}

TEST(EncoderSetTest, LeavesNothingBehind)
{
    const long allocations_before = bnum_allocs();
    LogCapture log;
    {
        const ObsContext context{VideoSettings{}, log.handler()};
        EncoderSet encoders{context};
        while (encoders.use_next_video_encoder()) {
        }
    }
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/console_listener.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::app::ConsoleEngineListener;
using sentiment::core::ClipInfo;
using sentiment::core::RecordingInfo;
using sentiment::core::EncoderBehindCause;
using sentiment::core::SaveFailure;
using sentiment::core::StopReason;

TEST(ConsoleEngineListenerTest, PrintsOneLinePerEvent)
{
    std::ostringstream out;
    ConsoleEngineListener listener{out};

    listener.on_clip_saved(ClipInfo{"C:\\Clips\\a.mp4", 30500ms});
    listener.on_clip_save_failed(SaveFailure::write_failed);
    listener.on_clip_save_failed(SaveFailure::timed_out);
    listener.on_clip_save_failed(SaveFailure::encoder_behind);
    listener.on_clip_save_failed(SaveFailure::pc_busy);
    listener.on_buffer_stopped(StopReason::encoder_failed);
    listener.on_recording_stopped(RecordingInfo{"C:\\Rec\\b.mp4", 125400ms}, StopReason::requested);
    listener.on_capture_target_changed(
        sentiment::core::CaptureTarget{.kind = sentiment::core::CaptureTarget::Kind::standby});
    listener.on_capture_target_changed(std::nullopt);
    listener.on_encoder_behind_changed(EncoderBehindCause::settings_too_high);
    listener.on_encoder_behind_changed(EncoderBehindCause::pc_busy);
    listener.on_encoder_behind_changed(std::nullopt);

    EXPECT_EQ(out.str(),
              "clip saved: C:\\Clips\\a.mp4 (30.5 s)\n"
              "clip not saved: the clip couldn't be written\n"
              "clip not saved: the save took too long\n"
              "clip not saved: the encoder is too slow for this size and frame rate\n"
              "clip not saved: this PC was too busy for the encoder to keep up\n"
              "replay buffer stopped: the encoder failed\n"
              "recording stopped: C:\\Rec\\b.mp4 (125.4 s), stopped as asked\n"
              "in standby: waiting for something to capture\n"
              "standby ended\n"
              "the encoder is too slow for this size and frame rate, so clips may not be saved\n"
              "this PC is too busy for the encoder to keep up, so clips may take longer to save\n"
              "the encoder keeps up again\n");
}

TEST(ConsoleEngineListenerTest, SaysSomethingForEveryStopReason)
{
    const StopReason reasons[] = {StopReason::requested,      StopReason::bad_path, StopReason::disk_full,
                                  StopReason::encoder_failed, StopReason::unsupported,
                                  StopReason::timed_out,      StopReason::unknown};
    for (const StopReason reason : reasons) {
        std::ostringstream out;
        ConsoleEngineListener listener{out};
        listener.on_buffer_stopped(reason);
        const std::string line = out.str();
        EXPECT_GT(line.size(), std::string{"replay buffer stopped: \n"}.size()) << static_cast<int>(reason);
    }
}

// guards against: lines from different engine threads being mixed into one another
// expected: every line comes out whole
// how: four threads print 50 clips each at once, and the output is split into lines
TEST(ConsoleEngineListenerTest, KeepsLinesFromDifferentThreadsApart)
{
    std::ostringstream out;
    ConsoleEngineListener listener{out};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 50; ++i) {
                listener.on_clip_saved(ClipInfo{"clip.mp4", 1000ms});
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }

    std::istringstream lines{out.str()};
    std::string line;
    int count = 0;
    while (std::getline(lines, line)) {
        EXPECT_EQ(line, "clip saved: clip.mp4 (1.0 s)");
        ++count;
    }
    EXPECT_EQ(count, 200);
}

} // namespace

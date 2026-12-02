// SPDX-License-Identifier: GPL-2.0-or-later

#include "log_capture.hpp"
#include "obs/libobs_replay_output.hpp"
#include "obs/obs_context.hpp"
#include "obs/obs_engine.hpp"
#include "recording_listener.hpp"

#include <gtest/gtest.h>
#include <util/bmem.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using sentiment::core::OutputState;
using sentiment::core::StopReason;
using sentiment::obs::EncoderVendor;
using sentiment::obs::LibobsReplaySettings;
using sentiment::obs::make_libobs_replay_output_factory;
using sentiment::obs::ObsContext;
using sentiment::obs::ObsEngine;
using sentiment::obs::OutputFactories;
using sentiment::obs::VideoSettings;
using sentiment::test::LogCapture;
using sentiment::test::RecordingListener;

namespace {

// waits for the condition, polling every 50 ms and giving up after 20 s
template <typename Condition>
bool wait_for(Condition condition)
{
    const auto give_up = std::chrono::steady_clock::now() + 20s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(50ms);
    }
    return true;
}

// a clip folder that is removed with the test
class ClipFolder {
public:
    ClipFolder()
        : path_{std::filesystem::temp_directory_path() / "sentiment-engine-clip-test"}
    {
        std::filesystem::remove_all(path_);
    }

    ~ClipFolder() { std::filesystem::remove_all(path_); }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// whether the file is an MP4: its first box is "ftyp", at bytes 4 to 8
bool looks_like_mp4(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    char header[8] = {};
    file.read(header, sizeof(header));
    return file.gcount() == 8 && std::string{header + 4, 4} == "ftyp";
}

// arms a real replay buffer, lets it record for a few seconds, saves a clip and disarms
void record_and_save_a_clip(const LibobsReplaySettings& settings, ClipFolder& folder)
{
    const ObsContext context{VideoSettings{}};
    RecordingListener listener;
    {
        ObsEngine engine{OutputFactories{make_libobs_replay_output_factory(context, settings), {}}};
        engine.set_listener(&listener);

        engine.arm_buffer();
        EXPECT_EQ(engine.status().buffer, OutputState::active);
        std::this_thread::sleep_for(4s);
        engine.save_clip();
        ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
        ASSERT_EQ(listener.clips().size(), 1u);
        EXPECT_TRUE(listener.save_failures().empty());

        const std::filesystem::path clip = listener.clips()[0].path;
        EXPECT_EQ(clip.parent_path().lexically_normal(), folder.path().lexically_normal());
        EXPECT_EQ(clip.extension(), ".mp4");
        EXPECT_GT(std::filesystem::file_size(clip), 10'000u);
        EXPECT_TRUE(looks_like_mp4(clip));

        engine.disarm_buffer();
        ASSERT_TRUE(wait_for([&] { return !listener.buffer_stops().empty(); }));
        EXPECT_EQ(listener.buffer_stops(), std::vector{StopReason::requested});
        EXPECT_EQ(engine.status().buffer, OutputState::stopped);
    }
}

} // namespace

// guards against: the engine's pieces working alone but not together: no clip, an empty or broken
// file, a missing event, or a buffer that doesn't stop
// expected: after arming and recording for 4 seconds, a save writes one MP4 into the clip folder
// and ends with one clip event; disarming ends with one stop event with reason requested
// how: run the real engine on the real capture and encoders (the best hardware encoder here)
TEST(ObsEngineLiveTest, SavesARealClipAndStopsTheBuffer)
{
    ClipFolder folder;
    LibobsReplaySettings settings;
    settings.directory = folder.path();
    record_and_save_a_clip(settings, folder);
}

// guards against: the software fallback not working on a PC whose hardware encoders fail
// expected: with every hardware vendor disabled, the buffer arms with x264 and saves a real clip
// how: the same run as above, with the three vendors turned off
TEST(ObsEngineLiveTest, SavesARealClipWithSoftwareEncoding)
{
    ClipFolder folder;
    LibobsReplaySettings settings;
    settings.directory = folder.path();
    settings.encoder.disabled_vendors = {EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};
    record_and_save_a_clip(settings, folder);
}

// number of files in the folder, 0 if it doesn't exist
std::size_t files_in(const std::filesystem::path& folder)
{
    std::size_t count = 0;
    if (std::filesystem::exists(folder)) {
        for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator{folder}) {
            ++count;
        }
    }
    return count;
}

// records for the given time, saves a clip on a real replay buffer and disarms it after the gap,
// then waits for the stop and for the outcome of the save
void save_and_disarm(const LibobsReplaySettings& settings, std::chrono::seconds recorded,
                     std::chrono::milliseconds gap, RecordingListener& listener)
{
    const ObsContext context{VideoSettings{}};
    ObsEngine engine{OutputFactories{make_libobs_replay_output_factory(context, settings), {}}};
    engine.set_listener(&listener);
    engine.arm_buffer();
    std::this_thread::sleep_for(recorded);

    engine.save_clip();
    std::this_thread::sleep_for(gap);
    engine.disarm_buffer();
    ASSERT_TRUE(wait_for([&] {
        return !listener.buffer_stops().empty() && !(listener.clips().empty() && listener.save_failures().empty());
    }));
}

// guards against: a clip that is being written when the buffer is disarmed getting lost. libobs
// finishes the clip while it destroys the output and signals saved as its last act, so an engine
// that stops listening before destroying the output reports the clip as failed, or never
// expected: the clip is reported once, as a valid MP4 in the folder, with the stop, and no failure
// how: record 15 s, so writing the clip takes a moment, save, and disarm 25 ms later: libobs starts
// writing at the next frame (under 17 ms at 60 fps) and is still writing when the stop comes
TEST(ObsEngineLiveTest, FinishesAClipThatIsBeingWrittenWhenDisarmed)
{
    ClipFolder folder;
    LibobsReplaySettings settings;
    settings.directory = folder.path();
    RecordingListener listener;
    save_and_disarm(settings, 15s, 25ms, listener);

    EXPECT_EQ(listener.buffer_stops(), std::vector{StopReason::requested});
    EXPECT_TRUE(listener.save_failures().empty());
    ASSERT_EQ(listener.clips().size(), 1u);
    EXPECT_TRUE(looks_like_mp4(listener.clips()[0].path));
    EXPECT_EQ(files_in(folder.path()), 1u);
}

// guards against: a save that the stop cut off (libobs drops it before writing) leaving the caller
// waiting for the save timeout, or being reported as a clip that doesn't exist
// expected: one outcome, matching the disk: no file and a write_failed, or (if a packet slipped in
// between the two requests) the clip as above; never a timeout
// how: save and disarm back to back
TEST(ObsEngineLiveTest, ReportsASaveThatTheStopCutOff)
{
    ClipFolder folder;
    LibobsReplaySettings settings;
    settings.directory = folder.path();
    RecordingListener listener;
    save_and_disarm(settings, 4s, 0ms, listener);

    EXPECT_EQ(listener.buffer_stops(), std::vector{StopReason::requested});
    ASSERT_EQ(listener.clips().size() + listener.save_failures().size(), 1u);
    if (listener.clips().empty()) {
        EXPECT_EQ(listener.save_failures(), std::vector{sentiment::core::SaveFailure::write_failed});
        EXPECT_EQ(files_in(folder.path()), 0u);
    } else {
        EXPECT_TRUE(looks_like_mp4(listener.clips()[0].path));
    }
}

// guards against: the engine, its output, encoders or sources outliving the engine's destruction
// with libobs still running, or leaking past libobs's shutdown
// expected: destroying an armed engine stops it, reports one stop, and leaves no "were remaining"
// line and no extra allocation in libobs
// how: arm, destroy the engine without disarming, then shut libobs down and look at its log
TEST(ObsEngineLiveTest, DestroyingAnArmedEngineLeavesNothingBehind)
{
    const long allocations_before = bnum_allocs();
    LogCapture log;
    RecordingListener listener;
    {
        const ObsContext context{VideoSettings{}, log.handler()};
        LibobsReplaySettings settings;
        settings.directory = std::filesystem::temp_directory_path() / "sentiment-engine-clip-test-unused";
        {
            ObsEngine engine{OutputFactories{make_libobs_replay_output_factory(context, settings), {}}};
            engine.set_listener(&listener);
            engine.arm_buffer();
            std::this_thread::sleep_for(1s);
        }
    }
    EXPECT_EQ(listener.buffer_stops(), std::vector{StopReason::requested});
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

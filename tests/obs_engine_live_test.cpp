// SPDX-License-Identifier: GPL-2.0-or-later

#include "interactive_desktop.hpp"
#include "log_capture.hpp"
#include "obs/encoder_choice.hpp"
#include "obs/encoder_set.hpp"
#include "obs/libobs_output.hpp"
#include "obs/monitor_size.hpp"
#include "obs/mp4_duration.hpp"
#include "obs/obs_context.hpp"
#include "obs/obs_engine.hpp"
#include "recording_listener.hpp"
#include "test_media.hpp"

#include <gtest/gtest.h>
#include <util/bmem.h>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using sentiment::core::OutputState;
using sentiment::core::StopReason;
using sentiment::obs::EncoderVendor;
using sentiment::obs::LibobsSettings;
using sentiment::obs::make_libobs_output_factories;
using sentiment::obs::ObsContext;
using sentiment::obs::ObsEngine;
using sentiment::obs::ObsEngineSettings;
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
void record_and_save_a_clip(const LibobsSettings& settings, ClipFolder& folder)
{
    ObsContext context{VideoSettings{}};
    RecordingListener listener;
    {
        ObsEngine engine{make_libobs_output_factories(context, settings)};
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
        // a Windows path all the way through, not libobs's forward slashes
        EXPECT_EQ(clip.native().find(L'/'), std::wstring::npos) << clip.string();
        EXPECT_GT(std::filesystem::file_size(clip), 10'000u);
        EXPECT_TRUE(looks_like_mp4(clip));
        // the buffer had about 4 s, and a clip is never longer than what was recorded
        EXPECT_GT(listener.clips()[0].duration, 2s);
        EXPECT_LT(listener.clips()[0].duration, 8s);

        engine.disarm_buffer();
        ASSERT_TRUE(wait_for([&] { return !listener.buffer_stops().empty(); }));
        EXPECT_EQ(listener.buffer_stops(), std::vector{StopReason::requested});
        EXPECT_EQ(engine.status().buffer, OutputState::stopped);
    }
}

// whether no other process or handle has the file open: opening it with no sharing succeeds only
// then. a recording that is still being written fails this
bool file_is_closed(const std::filesystem::path& path)
{
    const HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    ::CloseHandle(handle);
    return true;
}

// records for the given time on a real recording output, stops it, and checks the file at the
// moment the engine reports the stop
void record_and_stop(const LibobsSettings& settings, ClipFolder& folder, std::chrono::seconds recorded)
{
    ObsContext context{VideoSettings{}};
    ObsEngineSettings engine_settings;
    engine_settings.recordings_directory = folder.path();

    // checks the file when the stop is reported, which is when a caller would start using it
    class FileCheckingListener : public RecordingListener {
    public:
        void on_recording_stopped(const sentiment::core::RecordingInfo& recording,
                                  StopReason reason) override
        {
            closed_at_report = file_is_closed(recording.path);
            RecordingListener::on_recording_stopped(recording, reason);
        }
        std::atomic<bool> closed_at_report = false;
    };
    FileCheckingListener listener;

    ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
    engine.set_listener(&listener);
    const sentiment::core::RecordingInfo started = engine.start_recording();
    EXPECT_EQ(engine.status().recording, OutputState::active);
    EXPECT_EQ(started.path.parent_path().lexically_normal(), folder.path().lexically_normal());
    std::this_thread::sleep_for(recorded);

    engine.stop_recording();
    ASSERT_TRUE(wait_for([&] { return !listener.recordings().empty(); }));
    ASSERT_EQ(listener.recordings().size(), 1u);
    const auto [info, reason] = listener.recordings()[0];
    EXPECT_EQ(reason, StopReason::requested);
    EXPECT_EQ(info.path, started.path);
    EXPECT_GE(info.duration, recorded);
    EXPECT_TRUE(listener.closed_at_report);
    EXPECT_GT(std::filesystem::file_size(info.path), 10'000u);
    EXPECT_TRUE(looks_like_mp4(info.path));
    EXPECT_EQ(engine.status().recording, OutputState::stopped);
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
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    record_and_save_a_clip(settings, folder);
}

// guards against: the software fallback not working on a PC whose hardware encoders fail
// expected: with every hardware vendor disabled, the buffer arms with x264 and saves a real clip
// how: the same run as above, with the three vendors turned off
TEST(ObsEngineLiveTest, SavesARealClipWithSoftwareEncoding)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    settings.encoder.disabled_vendors = {EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};
    record_and_save_a_clip(settings, folder);
}

// guards against: clips shorter than the length the user chose. libobs only drops footage from one
// keyframe to the next, so a buffer of exactly that length is often shorter
// expected: once the buffer is full, every clip is at least as long as asked for
// how: fill a short buffer, then save clips at different times after a keyframe
TEST(ObsEngineLiveTest, AFullBufferSavesClipsOfAtLeastTheChosenLength)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    settings.buffer_length = 6s;
    ObsContext context{VideoSettings{}};
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(context, settings)};
    engine.set_listener(&listener);
    engine.arm_buffer();
    std::this_thread::sleep_for(9s);
    for (std::size_t saved = 1; saved <= 12; ++saved) {
        engine.save_clip();
        ASSERT_TRUE(wait_for([&] { return listener.clips().size() == saved || !listener.save_failures().empty(); }));
        ASSERT_EQ(listener.clips().size(), saved);
        const auto length = listener.clips().back().duration;
        EXPECT_GE(length, settings.buffer_length);
        std::this_thread::sleep_for(130ms);
    }
}

// guards against: a clip that is a valid file but shows nothing (black frames, as when screen
// capture is refused) or only part of the screen (a monitor larger than the canvas cropped to its
// corner), and a clip whose size isn't the one asked for
// expected: the first frame has the configured size, and its brightness is spread like a real
// desktop's, not flat like a black frame (every pixel 16) or an empty canvas
// how: save a real clip at a size that isn't the default, decode its first frame and measure it.
// needs a desktop with something on it, as every live test needs a monitor
TEST(ObsEngineLiveTest, SavedClipShowsTheScreenAtTheConfiguredSize)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    ObsContext context{VideoSettings{1280, 720, 30}};
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(context, settings)};
    engine.set_listener(&listener);
    engine.arm_buffer();
    std::this_thread::sleep_for(3s);
    engine.save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
    ASSERT_EQ(listener.clips().size(), 1u);

    const sentiment::test::FrameStats frame = sentiment::test::read_first_frame_stats(listener.clips()[0].path);
    EXPECT_EQ(frame.width, 1280);
    EXPECT_EQ(frame.height, 720);
    EXPECT_GT(frame.luma_deviation, 3.0) << "the frame looks flat: mean luma " << frame.mean_luma;
}

// guards against: a changed size, rate or number of tracks that libobs refuses while it runs, or that
// leaves clips black, at the old size, or in the old folder
// expected: the buffer runs again after each change, and a clip saved then has the new size, a real
// picture and the new tracks, in the new folder, whichever encoder makes it
// how: change an armed engine from 720p30 with two tracks to 1080p60 with one and to software
// encoding, saving a clip from each and measuring it. the picture is only looked at on an unlocked
// desktop
TEST(ObsEngineLiveTest, ChangesThePictureAndTheEncodersWhileItRuns)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path() / "before";
    ObsContext context{VideoSettings{1280, 720, 30}};
    const auto pipeline = std::make_shared<sentiment::obs::CapturePipeline>(context, settings);
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(pipeline, settings.capture.black_video_files)};
    engine.set_listener(&listener);
    engine.arm_buffer();

    std::size_t saved = 0;
    const auto expect_clip = [&](int width, int height, std::size_t tracks, const std::filesystem::path& directory) {
        std::this_thread::sleep_for(3s);
        engine.save_clip();
        ++saved;
        ASSERT_TRUE(wait_for([&] { return listener.clips().size() == saved || !listener.save_failures().empty(); }));
        ASSERT_EQ(listener.clips().size(), saved);
        const std::filesystem::path clip = listener.clips().back().path;
        EXPECT_EQ(clip.parent_path().lexically_normal(), directory.lexically_normal());
        const auto frame = sentiment::test::read_first_frame_stats(clip);
        EXPECT_EQ(frame.width, width);
        EXPECT_EQ(frame.height, height);
        if (sentiment::test::desktop_is_interactive()) {
            EXPECT_GT(frame.luma_deviation, 3.0) << "the frame looks flat: mean luma " << frame.mean_luma;
        }
        EXPECT_EQ(sentiment::test::read_media_contents(clip).audio.size(), tracks);
    };
    expect_clip(1280, 720, 2, folder.path() / "before");

    engine.set_clip_directory(folder.path() / "after");
    settings.encoder.separate_audio_tracks = false;
    auto result = engine.reconfigure([&] { pipeline->reconfigure(VideoSettings{1920, 1080, 60}, settings); });
    EXPECT_EQ(result.change_problem + result.arm_problem, "");
    EXPECT_TRUE(result.restarted);
    expect_clip(1920, 1080, 1, folder.path() / "after");

    settings.encoder.disabled_vendors = {EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};
    result = engine.reconfigure([&] { pipeline->reconfigure(VideoSettings{1280, 720, 30}, settings); });
    EXPECT_TRUE(result.restarted);
    expect_clip(1280, 720, 1, folder.path() / "after");
}

// guards against: a monitor whose own size the encoder refuses, or libobs changes by a few pixels
// expected: a clip of each monitor has exactly the size that monitor is to be recorded at
// how: point the capture at each monitor in turn, change the picture to its size, and measure a clip.
// covers the sizes of the monitors this PC has
TEST(ObsEngineLiveTest, RecordsEachMonitorAtItsOwnSize)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    ObsContext context{VideoSettings{1280, 720, 30}};
    const auto pipeline = std::make_shared<sentiment::obs::CapturePipeline>(context, settings);
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(pipeline, settings.capture.black_video_files)};
    engine.set_listener(&listener);
    engine.arm_buffer();

    std::size_t saved = 0;
    for (const std::string& id : sentiment::obs::monitor_ids()) {
        const auto size = sentiment::obs::monitor_picture_size(id);
        ASSERT_TRUE(size) << id;
        engine.select_monitor(id);
        const auto result =
            engine.reconfigure([&] { pipeline->reconfigure(VideoSettings{size->width, size->height, 30}, settings); });
        ASSERT_EQ(result.change_problem + result.arm_problem, "");
        std::this_thread::sleep_for(2s);
        engine.save_clip();
        ++saved;
        ASSERT_TRUE(wait_for([&] { return listener.clips().size() == saved || !listener.save_failures().empty(); }));
        ASSERT_EQ(listener.clips().size(), saved);
        const auto frame = sentiment::test::read_first_frame_stats(listener.clips().back().path);
        EXPECT_EQ(frame.width, static_cast<int>(size->width)) << id;
        EXPECT_EQ(frame.height, static_cast<int>(size->height)) << id;
    }
}

// guards against: a change libobs can't make leaving the engine with no encoders or no picture
// expected: the change is refused with a reason, and the buffer runs on as it was
// how: ask for a picture of no size, which libobs refuses, and save a clip afterwards
TEST(ObsEngineLiveTest, GoesOnAsItWasWhenAChangeIsRefused)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    ObsContext context{VideoSettings{1280, 720, 30}};
    const auto pipeline = std::make_shared<sentiment::obs::CapturePipeline>(context, settings);
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(pipeline, settings.capture.black_video_files)};
    engine.set_listener(&listener);
    engine.arm_buffer();
    const auto result = engine.reconfigure([&] { pipeline->reconfigure(VideoSettings{0, 0, 30}, settings); });
    EXPECT_NE(result.change_problem, "");
    EXPECT_TRUE(result.restarted);
    std::this_thread::sleep_for(3s);
    engine.save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
    ASSERT_EQ(listener.clips().size(), 1u);
    EXPECT_EQ(sentiment::test::read_first_frame_stats(listener.clips()[0].path).width, 1280);
}

// guards against: a switch that stops the buffer, loses the picture for good or isn't followed by
// libobs at all
// expected: the armed buffer survives the switch and saves, and a recording started after it shows
// a real picture
// how: arm, switch to each other monitor in turn, wait for libobs to log that its capture took the
// new id (a picture alone looks real without any switch), and record from each. needs two monitors
// with something on them
TEST(ObsEngineLiveTest, SwitchesMonitorsWhileTheBufferStaysArmed)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    LogCapture log;
    ObsContext context{VideoSettings{1280, 720, 30}, log.handler()};
    ObsEngineSettings engine_settings;
    engine_settings.recordings_directory = folder.path();
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
    engine.set_listener(&listener);
    const std::vector<sentiment::core::Monitor> monitors = engine.monitors();
    if (monitors.size() < 2) {
        GTEST_SKIP() << "only one monitor to capture";
    }
    engine.arm_buffer();
    std::this_thread::sleep_for(2s);

    std::size_t switches = 0;
    for (const sentiment::core::Monitor& monitor : monitors) {
        if (monitor.captured) {
            continue;
        }
        engine.select_monitor(monitor.id);
        ++switches;
        EXPECT_EQ(engine.status().monitor, monitor.id);
        EXPECT_TRUE(wait_for([&] { return log.contains("setting_id: " + monitor.id); })) << monitor.name;
        std::this_thread::sleep_for(2s);
        engine.start_recording();
        std::this_thread::sleep_for(1s);
        engine.stop_recording();
        ASSERT_TRUE(wait_for([&] { return listener.recordings().size() == switches; }));
        const auto frame = sentiment::test::read_first_frame_stats(listener.recordings().back().first.path);
        EXPECT_GT(frame.luma_deviation, 3.0) << monitor.name << " looks flat: mean luma " << frame.mean_luma;
    }
    EXPECT_EQ(engine.status().buffer, OutputState::active);
    engine.save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
    EXPECT_EQ(listener.clips().size(), 1u);
    EXPECT_TRUE(wait_for([&] { return listener.monitor_changes().size() == switches; }));
    EXPECT_TRUE(listener.buffer_stops().empty());
}

// guards against: Windows's ids not being what libobs opens, or a switch that stops the buffer
// expected: each listed device, none and the default can be selected while the buffer stays armed
// how: arm and walk through every device of both kinds on this machine
TEST(ObsEngineLiveTest, SwitchesAudioDevicesWhileTheBufferStaysArmed)
{
    ObsContext context{VideoSettings{}};
    ObsEngine engine{make_libobs_output_factories(context, LibobsSettings{})};
    engine.arm_buffer();
    for (const auto kind : {sentiment::core::AudioKind::desktop, sentiment::core::AudioKind::microphone}) {
        std::vector<std::string> ids{""};
        for (const sentiment::core::AudioDevice& device : engine.audio_devices(kind)) {
            ids.push_back(device.id);
        }
        ids.push_back("default");
        for (const std::string& id : ids) {
            engine.select_audio_device(kind, id);
            std::this_thread::sleep_for(std::chrono::milliseconds{300});
        }
        EXPECT_THROW(engine.select_audio_device(kind, "no such device"), sentiment::core::EngineError);
    }
    EXPECT_EQ(engine.status().buffer, sentiment::core::OutputState::active);
    EXPECT_EQ(engine.status().microphone, "default");
}

// an engine whose saved monitor is unplugged must still start, and say that it records another
TEST(ObsEngineLiveTest, CapturesThePrimaryMonitorWhenTheChosenOneIsMissing)
{
    LibobsSettings settings;
    settings.capture.monitor_id = "no such monitor";
    ObsContext context{VideoSettings{}};
    ObsEngine engine{make_libobs_output_factories(context, settings)};
    EXPECT_TRUE(engine.status().monitor_stand_in);
    bool primary_captured = false;
    for (const sentiment::core::Monitor& monitor : engine.monitors()) {
        primary_captured = primary_captured || (monitor.primary && monitor.captured);
    }
    EXPECT_TRUE(primary_captured);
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
void save_and_disarm(const LibobsSettings& settings, std::chrono::seconds recorded,
                     std::chrono::milliseconds gap, RecordingListener& listener)
{
    ObsContext context{VideoSettings{}};
    ObsEngine engine{make_libobs_output_factories(context, settings)};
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
    LibobsSettings settings;
    settings.clip_directory = folder.path();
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
    LibobsSettings settings;
    settings.clip_directory = folder.path();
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
        ObsContext context{VideoSettings{}, log.handler()};
        LibobsSettings settings;
        settings.clip_directory = std::filesystem::temp_directory_path() / "sentiment-engine-clip-test-unused";
        {
            ObsEngine engine{make_libobs_output_factories(context, settings)};
            engine.set_listener(&listener);
            engine.arm_buffer();
            std::this_thread::sleep_for(1s);
        }
    }
    EXPECT_EQ(listener.buffer_stops(), std::vector{StopReason::requested});
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

// XXX(mp4-output-stop-before-file-closed): checks the workaround for the file still being open
// guards against: a recording that isn't a playable file, or that is reported finished while the
// file is still open (libobs finalizes the MP4, signals stop, and only then flushes and closes the
// file), so a caller that moves or reads it gets a partial file
// expected: after a stop the engine reports one stop with reason requested, a duration at least as
// long as the recording, and the file is a non-empty MP4 that is closed at the moment of the report
// how: run the real engine on the real capture and encoders, record 4 s, stop, and open the file with
// no sharing from inside the listener
TEST(ObsEngineLiveTest, SavesARealRecordingAndClosesTheFileBeforeReportingIt)
{
    ClipFolder folder;
    LibobsSettings settings;
    record_and_stop(settings, folder, 4s);
}

// guards against: the software fallback not recording on a PC whose hardware encoders fail
// expected: with every hardware vendor disabled, a real recording is a closed, valid MP4
// how: the same run as above, with the three vendors turned off
TEST(ObsEngineLiveTest, SavesARealRecordingWithSoftwareEncoding)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.encoder.disabled_vendors = {EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};
    record_and_stop(settings, folder, 4s);
}

// guards against: the two outputs on one set of encoders interfering, so that recording stops the
// buffer, spoils a clip, or the engine can't stop both cleanly
// expected: a clip saves while a recording runs, both files are valid MP4s, and stopping the
// recording leaves the buffer armed
// how: arm the buffer and start a recording on the real engine, save a clip, stop the recording,
// then disarm
TEST(ObsEngineLiveTest, RecordsWhileTheReplayBufferIsArmed)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path() / "clips";
    ObsEngineSettings engine_settings;
    engine_settings.recordings_directory = folder.path() / "recordings";
    ObsContext context{VideoSettings{}};
    RecordingListener listener;
    {
        ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
        engine.set_listener(&listener);
        engine.arm_buffer();
        engine.start_recording();
        std::this_thread::sleep_for(4s);

        engine.save_clip();
        ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
        engine.stop_recording();
        ASSERT_TRUE(wait_for([&] { return !listener.recordings().empty(); }));
        EXPECT_EQ(engine.status().buffer, OutputState::active);
        EXPECT_EQ(engine.status().recording, OutputState::stopped);

        engine.disarm_buffer();
        ASSERT_TRUE(wait_for([&] { return !listener.buffer_stops().empty(); }));
    }
    ASSERT_EQ(listener.clips().size(), 1u);
    EXPECT_TRUE(looks_like_mp4(listener.clips()[0].path));
    ASSERT_EQ(listener.recordings().size(), 1u);
    EXPECT_TRUE(looks_like_mp4(listener.recordings()[0].first.path));
    EXPECT_EQ(listener.recordings()[0].second, StopReason::requested);
}

// guards against: a recording that misses its start, up to 2 s, because the encoder the buffer
// already runs is between two keyframes and a file can only begin at one
// expected: each file holds nearly all of the time between the start and the stop, wherever in the
// 2 s the start falls, and a clip saved afterwards is still whole
// how: arm the buffer, make 1 s recordings that start at different points of the 2 s, read the
// length of the footage from the files, then save a clip. skipped on an encoder that can't be asked
// for a keyframe
TEST(ObsEngineLiveTest, ARecordingStartsAtOnceWhileTheBufferIsArmed)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path() / "clips";
    ObsEngineSettings engine_settings;
    engine_settings.recordings_directory = folder.path() / "recordings";
    ObsContext context{VideoSettings{}};
    if (const sentiment::obs::EncoderSet encoders{context};
        !sentiment::obs::makes_keyframe_on_update(encoders.video_encoder_id())) {
        GTEST_SKIP() << encoders.video_encoder_id() << " makes keyframes only at its own pace";
    }
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
    engine.set_listener(&listener);
    engine.arm_buffer();
    for (std::size_t i = 0; i < 4; ++i) {
        std::this_thread::sleep_for(700ms);
        engine.start_recording();
        std::this_thread::sleep_for(1s);
        engine.stop_recording();
        ASSERT_TRUE(wait_for([&] { return listener.recordings().size() == i + 1; }));
        const auto footage = sentiment::obs::read_mp4_duration(listener.recordings()[i].first.path);
        EXPECT_GT(footage.value_or(0ms), 800ms) << "recording " << i;
    }
    engine.save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
    ASSERT_EQ(listener.clips().size(), 1u);
    EXPECT_GT(listener.clips()[0].duration, 6s);
}

// guards against: a clip or a recording with only the first audio track, or tracks an editor can't
// tell apart. the two are written by different muxers
// expected: both files have a desktop audio and a microphone track, in that order, with sound data
// in each, and with separate tracks off both have one
// how: record and save a clip with a real engine and read the files back. what is heard on which
// track is up to the mixes (CaptureSourcesTest.KeepsDesktopAudioAndMicrophoneInMixesOfTheirOwn)
void expect_audio_tracks(bool separate, const std::vector<std::string>& titles,
                         const std::vector<std::string>& programs = {})
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path() / "clips";
    settings.encoder.separate_audio_tracks = separate;
    settings.encoder.app_audio_tracks = programs;
    ObsEngineSettings engine_settings;
    engine_settings.recordings_directory = folder.path() / "recordings";
    ObsContext context{VideoSettings{}};
    RecordingListener listener;
    {
        ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
        engine.set_listener(&listener);
        engine.arm_buffer();
        engine.start_recording();
        std::this_thread::sleep_for(3s);
        engine.save_clip();
        ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
        engine.stop_recording();
        ASSERT_TRUE(wait_for([&] { return !listener.recordings().empty(); }));
    }
    ASSERT_EQ(listener.clips().size(), 1u);
    ASSERT_EQ(listener.recordings().size(), 1u);
    for (const auto& file : {listener.clips()[0].path, listener.recordings()[0].first.path}) {
        const auto contents = sentiment::test::read_media_contents(file);
        std::vector<std::string> found;
        for (const auto& track : contents.audio) {
            found.push_back(track.title);
            EXPECT_GT(track.packets.size(), 50u) << file.string() << ": " << track.title;
        }
        EXPECT_EQ(found, titles) << file.string();
    }
}

TEST(ObsEngineLiveTest, WritesDesktopAudioAndMicrophoneAsSeparateTracks)
{
    expect_audio_tracks(true, {"Desktop audio", "Microphone"});
}

TEST(ObsEngineLiveTest, WritesOneMixedTrackWhenAskedTo)
{
    expect_audio_tracks(false, {"Audio"}, {"a.exe"});
}

// guards against: a track that is missing, or in another place, because its program isn't running
// expected: a silent track for each program, after the other two and in the order of the setting
// how: name programs no PC has, and look at the files
TEST(ObsEngineLiveTest, WritesATrackForEachChosenProgram)
{
    expect_audio_tracks(true, {"Other desktop audio", "Microphone", "sentiment none b", "sentiment none a"},
                        {"sentiment none b.exe", "sentiment none a.exe"});
}

// guards against: a recording outliving the engine, leaking past libobs's shutdown, or never being
// reported when the engine is destroyed while recording
// expected: destroying a recording engine reports one stop, and leaves no "were remaining" line and
// no extra allocation in libobs
// how: start a recording, destroy the engine without stopping it, then shut libobs down
TEST(ObsEngineLiveTest, DestroyingARecordingEngineLeavesNothingBehind)
{
    ClipFolder folder;
    const long allocations_before = bnum_allocs();
    LogCapture log;
    RecordingListener listener;
    {
        ObsContext context{VideoSettings{}, log.handler()};
        LibobsSettings settings;
        ObsEngineSettings engine_settings;
        engine_settings.recordings_directory = folder.path();
        {
            ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
            engine.set_listener(&listener);
            engine.start_recording();
            std::this_thread::sleep_for(1s);
        }
    }
    ASSERT_EQ(listener.recordings().size(), 1u);
    EXPECT_EQ(listener.recordings()[0].second, StopReason::requested);
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

// guards against: the black video setting leaving MP4 files with a black picture where the user
// asked for audio only, or an extraction that loses the clip or the recording
// expected: with the monitor missing, black video and extract_audio, the clip and the recording are
// reported as .m4a files that are non-empty, hold no video, and have their MP4 deleted
// how: ask for a monitor that doesn't exist, run the real engine with the buffer armed and a
// recording going, save a clip, stop both, and look at the files and the folders
TEST(ObsEngineLiveTest, ExtractsTheAudioWhenTheMonitorIsMissing)
{
    ClipFolder folder;
    LibobsSettings settings;
    settings.capture.monitor_index = 99;
    settings.capture.missing_video = sentiment::obs::MissingVideo::black_video;
    settings.capture.black_video_files = sentiment::obs::BlackVideoFiles::extract_audio;
    settings.clip_directory = folder.path() / "clips";
    ObsEngineSettings engine_settings;
    engine_settings.recordings_directory = folder.path() / "recordings";
    ObsContext context{VideoSettings{}};
    RecordingListener listener;
    {
        ObsEngine engine{make_libobs_output_factories(context, settings), engine_settings};
        engine.set_listener(&listener);
        engine.arm_buffer();
        engine.start_recording();
        std::this_thread::sleep_for(4s);

        engine.save_clip();
        ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
        engine.stop_recording();
        ASSERT_TRUE(wait_for([&] { return !listener.recordings().empty(); }));
        engine.disarm_buffer();
        ASSERT_TRUE(wait_for([&] { return !listener.buffer_stops().empty(); }));
    }
    ASSERT_EQ(listener.clips().size(), 1u);
    ASSERT_EQ(listener.recordings().size(), 1u);
    const auto clip = listener.clips()[0].path;
    const auto recording = listener.recordings()[0].first.path;
    for (const auto& file : {clip, recording}) {
        EXPECT_EQ(file.extension(), ".m4a");
        EXPECT_GT(std::filesystem::file_size(file), 1'000u);
        EXPECT_TRUE(looks_like_mp4(file));
        std::filesystem::path media = file;
        EXPECT_FALSE(std::filesystem::exists(media.replace_extension(".mp4")));
    }
    EXPECT_GT(listener.clips()[0].duration, 2s);
}

// guards against: standby that leaves the real buffer running, a buffer that doesn't come back after it,
// and a clip that still has footage from before it
// expected: the buffer is stopped in standby and a save is refused; capturing the monitor again arms
// it, and a clip saved then is no longer than the time since
// how: record for longer than the clip may be, go to standby and back, and save after 3 s
TEST(ObsEngineLiveTest, RecordsNothingInStandbyAndStartsAfresh)
{
    using sentiment::core::CaptureTarget;
    ClipFolder folder;
    LibobsSettings settings;
    settings.clip_directory = folder.path();
    ObsContext context{VideoSettings{1280, 720, 30}};
    RecordingListener listener;
    ObsEngine engine{make_libobs_output_factories(context, settings)};
    engine.set_listener(&listener);
    engine.arm_buffer();
    std::this_thread::sleep_for(6s);

    engine.set_capture_target(CaptureTarget{.kind = CaptureTarget::Kind::standby});
    EXPECT_EQ(engine.status().buffer, OutputState::stopped);
    EXPECT_TRUE(engine.status().buffer_waiting);
    try {
        engine.save_clip();
        ADD_FAILURE() << "the save was accepted";
    } catch (const sentiment::core::EngineError& error) {
        EXPECT_EQ(error.code(), sentiment::core::EngineErrc::in_standby);
    }

    engine.set_capture_target(std::nullopt);
    EXPECT_EQ(engine.status().buffer, OutputState::active);
    EXPECT_FALSE(engine.status().buffer_waiting);
    std::this_thread::sleep_for(3s);
    engine.save_clip();
    ASSERT_TRUE(wait_for([&] { return !listener.clips().empty() || !listener.save_failures().empty(); }));
    ASSERT_EQ(listener.clips().size(), 1u);
    EXPECT_TRUE(looks_like_mp4(listener.clips()[0].path));
    EXPECT_GT(listener.clips()[0].duration, 1s);
    EXPECT_LT(listener.clips()[0].duration, 6s);
}

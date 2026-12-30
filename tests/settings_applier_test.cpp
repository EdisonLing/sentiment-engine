// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/settings_applier.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::app::MonitorLookTimes;
using sentiment::app::SettingsApplier;
using sentiment::app::SettingsTargets;
using sentiment::config::EngineConfig;
using sentiment::config::parse_config;
using sentiment::core::AppliedSettings;
using sentiment::core::AudioKind;
using sentiment::core::BufferRestart;
using sentiment::core::PictureSize;
using sentiment::core::SettingProblem;
using sentiment::core::StopReason;
using sentiment::obs::VideoSettings;
using Keys = std::vector<std::string>;

// an applier whose settings file is the text below, over parts that note what they are told
class SettingsApplierTest : public ::testing::Test {
protected:
    // a monitor's size that changes by itself doesn't settle in the time a test takes
    SettingsApplierTest()
        : SettingsApplierTest{MonitorLookTimes{5ms, 1h}}
    {
    }

    // an applier that looks at the monitor at these times
    explicit SettingsApplierTest(const MonitorLookTimes& look_times)
        : applier_{EngineConfig{}, EngineConfig{}.video, [this] { return load(); }, targets(),
                   [this](const AppliedSettings& result) {
                       const std::lock_guard lock{mutex_};
                       reports_.push_back(result);
                       changed_.notify_all();
                   },
                   look_times}
    {
    }

    // the settings the file holds
    EngineConfig load() const
    {
        if (unusable_) {
            throw std::runtime_error{"unusable file"};
        }
        return parse_config(file_, EngineConfig{});
    }

    // notes the call, or throws if the test said that this part refuses
    void take(const std::string& part, const std::string& value)
    {
        const std::lock_guard lock{mutex_};
        if (refusing_ == part) {
            throw std::runtime_error{"refused"};
        }
        taken_.emplace_back(part, value);
    }

    // the parts
    SettingsTargets targets()
    {
        SettingsTargets targets;
        targets.set_clip_directory = [this](const auto& path) { take("clips", path.string()); };
        targets.set_recordings_directory = [this](const auto& path) { take("recordings", path.string()); };
        targets.set_video_bitrate = [this](auto kbps) { take("bitrate", std::to_string(kbps)); };
        targets.set_noise_reduction = [this](bool on) { take("noise", on ? "on" : "off"); };
        targets.set_save_sound = [this](auto sound) { take("sound", std::to_string(static_cast<int>(sound))); };
        targets.set_save_clip_hotkey = [this](const auto& keys) { take("hotkey", keys); };
        targets.select_monitor = [this](const auto& id) { take("monitor", id); };
        targets.select_audio_device = [this](AudioKind kind, const auto& id) {
            take(kind == AudioKind::desktop ? "desktop" : "microphone", id);
        };
        targets.restart_buffer = [this](const EngineConfig& config) {
            const std::lock_guard lock{mutex_};
            ++restarts_asked_;
            changed_.notify_all();
            if (!restart_.refused_for_recording) {
                restarted_with_.push_back(config);
            }
            return restart_;
        };
        targets.monitor_size = [this] {
            const std::lock_guard lock{mutex_};
            return monitor_size_;
        };
        return targets;
    }

    // waits for what became of settings that waited
    std::optional<AppliedSettings> next_report()
    {
        std::unique_lock lock{mutex_};
        if (!changed_.wait_for(lock, 5s, [this] { return !reports_.empty(); })) {
            return std::nullopt;
        }
        return std::exchange(reports_, {}).front();
    }

    // changes the size of the captured monitor, or takes the monitor away
    void set_monitor(std::optional<PictureSize> size)
    {
        const std::lock_guard lock{mutex_};
        monitor_size_ = size;
    }

    // turns the following on with this monitor, and forgets what that caused
    void follow_monitor(PictureSize size)
    {
        set_monitor(size);
        file_ = R"({"output_size_follows_monitor": true})";
        applier_.apply();
        const std::lock_guard lock{mutex_};
        restarted_with_.clear();
        restarts_asked_ = 0;
    }

    // waits until the buffer was asked to start over, done or refused
    bool restart_was_asked()
    {
        std::unique_lock lock{mutex_};
        return changed_.wait_for(lock, 5s, [this] { return restarts_asked_ > 0; });
    }

    // the pictures the buffer started over with
    std::vector<VideoSettings> pictures()
    {
        const std::lock_guard lock{mutex_};
        std::vector<VideoSettings> pictures;
        for (const EngineConfig& config : restarted_with_) {
            pictures.push_back(config.video);
        }
        return pictures;
    }

    // ends the recording that is in the way, as the engine reports it
    void end_recording()
    {
        {
            const std::lock_guard lock{mutex_};
            restart_ = {.restarted = true};
        }
        applier_.on_recording_stopped({}, StopReason::requested);
    }

    std::string file_ = "{}";
    bool unusable_ = false;
    std::mutex mutex_;
    std::string refusing_;
    std::vector<std::pair<std::string, std::string>> taken_;
    BufferRestart restart_{.restarted = true};
    std::vector<EngineConfig> restarted_with_;
    int restarts_asked_ = 0;
    std::optional<PictureSize> monitor_size_;
    // a report arrived, or the buffer was asked to start over
    std::condition_variable changed_;
    std::vector<AppliedSettings> reports_;
    // last, as its thread uses the others
    SettingsApplier applier_;
};

// the same, for a monitor whose changed size counts at once
class SettledMonitorTest : public SettingsApplierTest {
protected:
    SettledMonitorTest()
        : SettingsApplierTest{MonitorLookTimes{5ms, 0ms}}
    {
    }
};

constexpr PictureSize k4k{3840, 2160};
constexpr PictureSize k1440p{2560, 1440};
const Keys kFollowKey{"output_size_follows_monitor"};

} // namespace

TEST_F(SettingsApplierTest, DoesNothingWhenNothingChanged)
{
    EXPECT_TRUE(applier_.apply().empty());
    EXPECT_TRUE(taken_.empty());
    EXPECT_TRUE(restarted_with_.empty());
}

// guards against: a setting that reaches the wrong part or none, footage dropped for one that doesn't
// need it, or a setting used again and again
// expected: each goes to its part once, all are in the reply, and the buffer isn't touched
// how: change every setting that can be used at once, and apply twice
TEST_F(SettingsApplierTest, UsesWhatItCanWithoutTouchingTheBuffer)
{
    file_ = R"({"clip_directory": "C:\\Clips", "recordings_directory": "C:\\Recordings", "video_bitrate_kbps": 5000,
                "microphone_noise_reduction": true, "save_sound": "pop", "save_clip_hotkey": "ctrl+f9",
                "auto_arm": false, "desktop_audio_device_id": "speakers", "microphone_device_id": "",
                "monitor_id": "left"})";
    const AppliedSettings result = applier_.apply();
    const std::vector<std::pair<std::string, std::string>> expected{
        {"clips", "C:\\Clips"}, {"recordings", "C:\\Recordings"}, {"bitrate", "5000"},      {"noise", "on"},
        {"sound", "2"},         {"hotkey", "ctrl+f9"},            {"desktop", "speakers"}, {"microphone", ""},
        {"monitor", "left"}};
    EXPECT_EQ(taken_, expected);
    EXPECT_EQ(result.applied, (Keys{"clip_directory", "recordings_directory", "video_bitrate_kbps",
                                    "microphone_noise_reduction", "save_sound", "save_clip_hotkey", "auto_arm",
                                    "desktop_audio_device_id", "microphone_device_id", "monitor_id"}));
    EXPECT_TRUE(result.waiting.empty() && result.needs_restart.empty() && result.problems.empty());
    EXPECT_FALSE(result.buffer_restarted);
    EXPECT_TRUE(restarted_with_.empty());
    EXPECT_TRUE(applier_.apply().empty());
    EXPECT_EQ(taken_, expected);
}

// guards against: the footage dropped once for every setting instead of once for all, or a setting
// that needs it not being used
// expected: one restart with all of them, and the reply says that the footage is gone
// how: change every setting that outputs and encoders are made with
TEST_F(SettingsApplierTest, StartsTheBufferOverOnceForAllSettingsThatNeedIt)
{
    file_ = R"({"output_width": 1280, "output_height": 720, "fps": 30, "buffer_length_seconds": 60,
                "audio_bitrate_kbps": 96, "separate_audio_tracks": false, "app_audio_tracks": ["a.exe"],
                "disabled_encoder_vendors": ["amd"]})";
    const AppliedSettings result = applier_.apply();
    ASSERT_EQ(restarted_with_.size(), 1u);
    EXPECT_EQ(sentiment::config::config_to_text(restarted_with_[0]), sentiment::config::config_to_text(load()));
    EXPECT_EQ(result.applied.size(), 8u);
    EXPECT_TRUE(result.buffer_restarted);
    EXPECT_TRUE(taken_.empty());
    EXPECT_TRUE(applier_.apply().empty());
    EXPECT_EQ(restarted_with_.size(), 1u);
}

// guards against: a recording cut off by a setting, a setting forgotten after the recording, or used
// without anyone being told
// expected: it waits, what doesn't need the buffer is used at once, and when the recording ends the
// waiting one is used and reported, once
// how: refuse the restart as during a recording, apply twice, then end the recording twice
TEST_F(SettingsApplierTest, WaitsForARecordingToEnd)
{
    restart_ = {.refused_for_recording = true};
    file_ = R"({"fps": 30, "microphone_noise_reduction": true})";
    AppliedSettings result = applier_.apply();
    EXPECT_EQ(result.applied, Keys{"microphone_noise_reduction"});
    EXPECT_EQ(result.waiting, Keys{"fps"});
    EXPECT_FALSE(result.buffer_restarted);
    result = applier_.apply();
    EXPECT_TRUE(result.applied.empty());
    EXPECT_EQ(result.waiting, Keys{"fps"});

    end_recording();
    const auto report = next_report();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->applied, Keys{"fps"});
    EXPECT_TRUE(report->buffer_restarted);
    ASSERT_EQ(restarted_with_.size(), 1u);
    EXPECT_EQ(restarted_with_[0].video.fps, 30u);

    end_recording();
    EXPECT_TRUE(applier_.apply().empty());
    const std::lock_guard lock{mutex_};
    EXPECT_TRUE(reports_.empty());
    EXPECT_EQ(restarted_with_.size(), 1u);
}

// a setting put back while it waits has nothing to wait for, so the footage must be kept
TEST_F(SettingsApplierTest, ForgetsAWaitingSettingThatIsPutBack)
{
    restart_ = {.refused_for_recording = true};
    file_ = R"({"fps": 30})";
    EXPECT_EQ(applier_.apply().waiting, Keys{"fps"});
    file_ = "{}";
    EXPECT_TRUE(applier_.apply().empty());
    end_recording();
    file_ = R"({"video_bitrate_kbps": 5000})";
    EXPECT_EQ(applier_.apply().applied, Keys{"video_bitrate_kbps"});
    EXPECT_TRUE(restarted_with_.empty());
}

TEST_F(SettingsApplierTest, NamesTheSettingsThatNeedARestartEachTime)
{
    file_ = R"({"missing_video": "black_video", "black_video_files": "extract_audio", "monitor_index": 1})";
    const Keys expected{"monitor_index", "missing_video", "black_video_files"};
    EXPECT_EQ(applier_.apply().needs_restart, expected);
    const AppliedSettings again = applier_.apply();
    EXPECT_EQ(again.needs_restart, expected);
    EXPECT_TRUE(again.applied.empty());
}

// guards against: one refused setting keeping the others from being used, or being reported as in
// use; a client that listens for the keys itself relies on that
// expected: the refused one is a problem and not applied, the next one is used, and it is tried again
// how: have the hotkey refused, then taken
TEST_F(SettingsApplierTest, ReportsARefusedSettingAndUsesTheRest)
{
    refusing_ = "hotkey";
    file_ = R"({"save_clip_hotkey": "ctrl+f9", "microphone_device_id": ""})";
    const AppliedSettings result = applier_.apply();
    EXPECT_EQ(result.applied, Keys{"microphone_device_id"});
    EXPECT_EQ(result.problems, (std::vector<SettingProblem>{{"save_clip_hotkey", "refused"}}));

    refusing_.clear();
    EXPECT_EQ(applier_.apply().applied, Keys{"save_clip_hotkey"});
}

// guards against: a failed change reported as in use, or a buffer that stays off without a word
// expected: a change that failed is a problem of its settings and tried again; one that was made but
// left the buffer off is in use, with a problem of no setting
// how: have the restart fail in each way
TEST_F(SettingsApplierTest, ReportsWhatWentWrongInARestart)
{
    file_ = R"({"fps": 30})";
    restart_ = {.restarted = true, .change_problem = "no picture"};
    AppliedSettings result = applier_.apply();
    EXPECT_TRUE(result.applied.empty());
    EXPECT_TRUE(result.buffer_restarted);
    EXPECT_EQ(result.problems, (std::vector<SettingProblem>{{"fps", "no picture"}}));

    restart_ = {.arm_problem = "no encoder"};
    result = applier_.apply();
    EXPECT_EQ(result.applied, Keys{"fps"});
    EXPECT_FALSE(result.buffer_restarted);
    ASSERT_EQ(result.problems.size(), 1u);
    EXPECT_EQ(result.problems[0].key, "");
    EXPECT_NE(result.problems[0].problem.find("no encoder"), std::string::npos);
}

TEST_F(SettingsApplierTest, ChangesNothingWhenTheFileIsUnusable)
{
    unusable_ = true;
    EXPECT_THROW(applier_.apply(), std::runtime_error);
    EXPECT_TRUE(taken_.empty());
    unusable_ = false;
    file_ = R"({"save_sound": "pop"})";
    EXPECT_EQ(applier_.apply().applied, Keys{"save_sound"});
}

// guards against: the monitor's size used although nobody asked, or the chosen size lost for good
// expected: the monitor's size while the setting is on, and the one in the file before and after
// how: turn it on together with another rate, then off
TEST_F(SettingsApplierTest, RecordsAtTheMonitorsSizeOnlyWhileAskedTo)
{
    set_monitor(k4k);
    EXPECT_TRUE(applier_.apply().empty());
    file_ = R"({"output_size_follows_monitor": true, "fps": 30})";
    AppliedSettings result = applier_.apply();
    EXPECT_EQ(result.applied, (Keys{"output_size_follows_monitor", "fps"}));
    EXPECT_TRUE(result.buffer_restarted);
    file_ = R"({"fps": 30})";
    result = applier_.apply();
    EXPECT_EQ(result.applied, kFollowKey);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{3840, 2160, 30}, {1920, 1080, 30}}));
}

// guards against: footage dropped for a setting that changes nothing about the picture
// expected: the settings count as applied and the buffer is left alone, until the size does change
// how: follow a monitor that has the size in use, change the size in the file, then stop following
TEST_F(SettingsApplierTest, KeepsTheFootageWhenThePictureStaysTheSame)
{
    set_monitor(PictureSize{1920, 1080});
    file_ = R"({"output_size_follows_monitor": true})";
    AppliedSettings result = applier_.apply();
    EXPECT_EQ(result.applied, kFollowKey);
    EXPECT_FALSE(result.buffer_restarted);
    file_ = R"({"output_size_follows_monitor": true, "output_width": 1280, "output_height": 720})";
    result = applier_.apply();
    EXPECT_EQ(result.applied, (Keys{"output_width", "output_height"}));
    EXPECT_FALSE(result.buffer_restarted);
    EXPECT_TRUE(pictures().empty());

    file_ = R"({"output_width": 1280, "output_height": 720})";
    EXPECT_TRUE(applier_.apply().buffer_restarted);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{1280, 720, 60}}));
}

TEST_F(SettingsApplierTest, GoesToTheSizeOfAnotherMonitorAtOnce)
{
    follow_monitor(k4k);
    set_monitor(k1440p);
    applier_.on_monitor_changed("left");
    const auto report = next_report();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->applied, kFollowKey);
    EXPECT_TRUE(report->buffer_restarted);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{2560, 1440, 60}}));

    // the same through the settings file
    set_monitor(k4k);
    file_ = R"({"output_size_follows_monitor": true, "monitor_id": "right"})";
    const AppliedSettings result = applier_.apply();
    EXPECT_EQ(result.applied, (Keys{"monitor_id", "output_size_follows_monitor"}));
    EXPECT_TRUE(result.buffer_restarted);
    EXPECT_EQ(pictures().back(), (VideoSettings{3840, 2160, 60}));
}

TEST_F(SettledMonitorTest, GoesToAChangedResolution)
{
    follow_monitor(k4k);
    set_monitor(k1440p);
    const auto report = next_report();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->applied, kFollowKey);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{2560, 1440, 60}}));
}

// guards against: footage dropped for a size that may be gone in a moment, only because some other
// setting changed meanwhile
// expected: a setting that doesn't need the buffer leaves it alone; one that does takes the size along
// how: change the size, which doesn't settle in this test, then one setting of each kind
TEST_F(SettingsApplierTest, LeavesAChangingResolutionAloneUntilItHasSettled)
{
    follow_monitor(k4k);
    set_monitor(k1440p);
    file_ = R"({"output_size_follows_monitor": true, "microphone_noise_reduction": true})";
    EXPECT_FALSE(applier_.apply().buffer_restarted);
    EXPECT_TRUE(pictures().empty());
    file_ = R"({"output_size_follows_monitor": true, "microphone_noise_reduction": true, "fps": 30})";
    EXPECT_TRUE(applier_.apply().buffer_restarted);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{2560, 1440, 30}}));
}

// guards against: a recording cut off by a new resolution, or the new size forgotten after it
// expected: nothing happens until the recording ends, then the size the monitor has by then is used
// how: refuse the restart as during a recording, and change the size twice
TEST_F(SettledMonitorTest, WaitsForARecordingToEnd)
{
    follow_monitor(k4k);
    {
        const std::lock_guard lock{mutex_};
        restart_ = {.refused_for_recording = true};
    }
    set_monitor(k1440p);
    ASSERT_TRUE(restart_was_asked());
    // asking again keeps it waiting
    EXPECT_EQ(applier_.apply().waiting, kFollowKey);
    set_monitor(PictureSize{1280, 720});
    end_recording();
    const auto report = next_report();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->applied, kFollowKey);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{1280, 720, 60}}));
}

// a size that is back when the recording ends has nothing to wait for, so the footage must be kept
TEST_F(SettledMonitorTest, KeepsTheFootageIfTheSizeIsBackAfterARecording)
{
    follow_monitor(k4k);
    {
        const std::lock_guard lock{mutex_};
        restart_ = {.refused_for_recording = true};
    }
    set_monitor(k1440p);
    ASSERT_TRUE(restart_was_asked());
    set_monitor(k4k);
    end_recording();
    EXPECT_TRUE(applier_.apply().empty());
    EXPECT_TRUE(pictures().empty());
}

TEST_F(SettledMonitorTest, KeepsTheSizeWhileTheMonitorIsGone)
{
    follow_monitor(k4k);
    set_monitor(std::nullopt);
    applier_.on_monitor_changed("left");
    file_ = R"({"output_size_follows_monitor": true, "fps": 30})";
    EXPECT_TRUE(applier_.apply().buffer_restarted);
    EXPECT_EQ(pictures(), (std::vector<VideoSettings>{{3840, 2160, 30}}));
}

// guards against: the buffer started over every second for a size that can't be used, which would leave
// nothing to save
// expected: one try, told as a problem, and another only when asked for
// how: have the change fail, look many times, then apply the settings again
TEST_F(SettledMonitorTest, TriesASizeThatIsRefusedOnlyOnce)
{
    follow_monitor(k4k);
    {
        const std::lock_guard lock{mutex_};
        restart_ = {.restarted = true, .change_problem = "too large"};
    }
    set_monitor(k1440p);
    const auto report = next_report();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->problems, (std::vector<SettingProblem>{{"output_size_follows_monitor", "too large"}}));
    // some twenty looks
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(pictures().size(), 1u);

    {
        const std::lock_guard lock{mutex_};
        restart_ = {.restarted = true};
    }
    applier_.apply();
    ASSERT_TRUE(next_report());
    EXPECT_EQ(pictures().size(), 2u);
}

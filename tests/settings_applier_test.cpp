// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/settings_applier.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::app::SettingsApplier;
using sentiment::app::SettingsTargets;
using sentiment::config::EngineConfig;
using sentiment::config::parse_config;
using sentiment::core::AppliedSettings;
using sentiment::core::AudioKind;
using sentiment::core::BufferRestart;
using sentiment::core::SettingProblem;
using sentiment::core::StopReason;
using Keys = std::vector<std::string>;

// an applier whose settings file is the text below, over parts that note what they are told
class SettingsApplierTest : public ::testing::Test {
protected:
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
            if (!restart_.refused_for_recording) {
                restarted_with_.push_back(config);
            }
            return restart_;
        };
        return targets;
    }

    // waits for what became of settings that waited
    std::optional<AppliedSettings> next_report()
    {
        std::unique_lock lock{mutex_};
        if (!reported_.wait_for(lock, 5s, [this] { return !reports_.empty(); })) {
            return std::nullopt;
        }
        return std::exchange(reports_, {}).front();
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
    std::condition_variable reported_;
    std::vector<AppliedSettings> reports_;
    SettingsApplier applier_{EngineConfig{}, [this] { return load(); }, targets(), [this](const AppliedSettings& result) {
                                 const std::lock_guard lock{mutex_};
                                 reports_.push_back(result);
                                 reported_.notify_all();
                             }};
};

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

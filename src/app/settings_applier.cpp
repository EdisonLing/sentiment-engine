// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/settings_applier.hpp"

#include <algorithm>
#include <exception>
#include <iterator>
#include <string_view>
#include <utility>

namespace sentiment::app {

namespace {

using config::EngineConfig;
using core::AppliedSettings;

// the settings that outputs and encoders are made with
constexpr std::string_view kBufferRestartKeys[] = {
    "buffer_length_seconds", "audio_bitrate_kbps", "separate_audio_tracks",    "output_width",
    "output_height",         "fps",                "disabled_encoder_vendors", "app_audio_tracks",
};

// what to do when there is no picture is settled as the engine starts, and the index is only a way to
// choose the first monitor
constexpr std::string_view kStartKeys[] = {"monitor_index", "missing_video", "black_video_files"};

// whether the key is one of the list
template <typename List>
bool is_one_of(const std::string& key, const List& list)
{
    return std::find(std::begin(list), std::end(list), key) != std::end(list);
}

// the config with the settings of kBufferRestartKeys taken from another
EngineConfig with_buffer_settings(EngineConfig config, const EngineConfig& from)
{
    config.video = from.video;
    config.libobs.buffer_length = from.libobs.buffer_length;
    config.libobs.encoder.audio_bitrate_kbps = from.libobs.encoder.audio_bitrate_kbps;
    config.libobs.encoder.separate_audio_tracks = from.libobs.encoder.separate_audio_tracks;
    config.libobs.encoder.app_audio_tracks = from.libobs.encoder.app_audio_tracks;
    config.libobs.encoder.disabled_vendors = from.libobs.encoder.disabled_vendors;
    return config;
}

} // namespace

// nothing waits at first
SettingsApplier::SettingsApplier(EngineConfig running, std::function<EngineConfig()> load, SettingsTargets targets,
                                 std::function<void(const AppliedSettings&)> report)
    : load_{std::move(load)}
    , targets_{std::move(targets)}
    , report_{std::move(report)}
    , running_{running}
    , wanted_{std::move(running)}
    // started once everything it uses exists
    , thread_{[this](std::stop_token stop) { run(stop); }}
{
}

// a setting that waits, needs a restart or failed isn't in running_, so it counts as changed again
AppliedSettings SettingsApplier::apply()
{
    const std::lock_guard lock{apply_mutex_};
    wanted_ = load_();
    const std::vector<std::string> changed = config::changed_keys(running_, wanted_);
    AppliedSettings result;
    apply_live(changed, result);
    apply_with_buffer_restart(changed, result);
    for (const std::string& key : changed) {
        if (is_one_of(key, kStartKeys)) {
            result.needs_restart.push_back(key);
        }
    }
    return result;
}

// each setting on its own, so one that fails doesn't keep the others from being used
void SettingsApplier::apply_live(const std::vector<std::string>& changed, AppliedSettings& result)
{
    // hands the setting to its part, and keeps it as running once the part has taken it
    const auto apply_key = [&](const char* key, auto& running, const auto& wanted, const auto& use) {
        if (!is_one_of(key, changed)) {
            return;
        }
        try {
            use(wanted);
            running = wanted;
            result.applied.emplace_back(key);
        } catch (const std::exception& error) {
            result.problems.push_back({key, error.what()});
        }
    };
    obs::LibobsSettings& running = running_.libobs;
    const obs::LibobsSettings& wanted = wanted_.libobs;
    apply_key("clip_directory", running.clip_directory, wanted.clip_directory, targets_.set_clip_directory);
    apply_key("recordings_directory", running_.recordings_directory, wanted_.recordings_directory,
              targets_.set_recordings_directory);
    apply_key("video_bitrate_kbps", running.encoder.video_bitrate_kbps, wanted.encoder.video_bitrate_kbps,
              targets_.set_video_bitrate);
    apply_key("microphone_noise_reduction", running.capture.microphone_noise_reduction,
              wanted.capture.microphone_noise_reduction, targets_.set_noise_reduction);
    apply_key("save_sound", running_.save_sound, wanted_.save_sound, targets_.set_save_sound);
    apply_key("save_clip_hotkey", running_.save_clip_hotkey, wanted_.save_clip_hotkey, targets_.set_save_clip_hotkey);
    // an engine that runs has started already
    apply_key("auto_arm", running_.auto_arm, wanted_.auto_arm, [](bool) {});
    apply_key("desktop_audio_device_id", running.capture.desktop_audio_device_id,
              wanted.capture.desktop_audio_device_id,
              [this](const std::string& id) { targets_.select_audio_device(core::AudioKind::desktop, id); });
    apply_key("microphone_device_id", running.capture.microphone_device_id, wanted.capture.microphone_device_id,
              [this](const std::string& id) { targets_.select_audio_device(core::AudioKind::microphone, id); });
    if (wanted.capture.monitor_id.empty() && is_one_of("monitor_id", changed)) {
        // from now on the index chooses, which happens as the engine starts
        result.needs_restart.emplace_back("monitor_id");
    } else {
        apply_key("monitor_id", running.capture.monitor_id, wanted.capture.monitor_id, targets_.select_monitor);
    }
}

// all of them at once, so the buffer starts over only once
void SettingsApplier::apply_with_buffer_restart(const std::vector<std::string>& changed, AppliedSettings& result)
{
    std::vector<std::string> keys;
    std::copy_if(changed.begin(), changed.end(), std::back_inserter(keys),
                 [](const std::string& key) { return is_one_of(key, kBufferRestartKeys); });
    waiting_ = false;
    if (keys.empty()) {
        return;
    }
    EngineConfig next = with_buffer_settings(running_, wanted_);
    const core::BufferRestart restart = targets_.restart_buffer(next);
    if (restart.refused_for_recording) {
        waiting_ = true;
        result.waiting = std::move(keys);
        return;
    }
    result.buffer_restarted = restart.restarted;
    if (restart.change_problem.empty()) {
        running_ = std::move(next);
        result.applied.insert(result.applied.end(), keys.begin(), keys.end());
    } else {
        for (const std::string& key : keys) {
            result.problems.push_back({key, restart.change_problem});
        }
    }
    if (!restart.arm_problem.empty()) {
        result.problems.push_back({"", "clipping couldn't start again: " + restart.arm_problem});
    }
}

// only notes it: the engine's events wait while a listener runs
void SettingsApplier::on_recording_stopped(const core::RecordingInfo& /*recording*/, core::StopReason /*reason*/)
{
    {
        const std::lock_guard lock{ended_mutex_};
        recording_ended_ = true;
    }
    ended_wake_.notify_all();
}

// a recording that ends while settings are being applied is noted before the lock is free, so what
// that leaves waiting is still found here. another recording that began meanwhile makes it wait again
void SettingsApplier::run(std::stop_token stop)
{
    std::unique_lock ended_lock{ended_mutex_};
    while (ended_wake_.wait(ended_lock, stop, [this] { return recording_ended_; }) && !stop.stop_requested()) {
        recording_ended_ = false;
        ended_lock.unlock();
        AppliedSettings result;
        {
            const std::lock_guard lock{apply_mutex_};
            if (waiting_) {
                apply_with_buffer_restart(config::changed_keys(running_, wanted_), result);
            }
        }
        if (!result.empty() && result.waiting.empty()) {
            report_(result);
        }
        ended_lock.lock();
    }
}

} // namespace sentiment::app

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
    "output_height",         "fps",                "disabled_encoder_vendors", "output_size_follows_monitor",
    "app_audio_tracks",
};

// the setting a new size of the monitor is told by
constexpr const char* kFollowKey = "output_size_follows_monitor";

// those of them that only matter for the size of the picture, which may be the same afterwards
constexpr std::string_view kSizeKeys[] = {"output_width", "output_height", kFollowKey};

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
    config.output_size_follows_monitor = from.output_size_follows_monitor;
    config.libobs.buffer_length = from.libobs.buffer_length;
    config.libobs.encoder.audio_bitrate_kbps = from.libobs.encoder.audio_bitrate_kbps;
    config.libobs.encoder.separate_audio_tracks = from.libobs.encoder.separate_audio_tracks;
    config.libobs.encoder.app_audio_tracks = from.libobs.encoder.app_audio_tracks;
    config.libobs.encoder.disabled_vendors = from.libobs.encoder.disabled_vendors;
    return config;
}

// the size of the picture
core::PictureSize size_of(const obs::VideoSettings& picture)
{
    return {picture.width, picture.height};
}

} // namespace

// nothing waits at first
SettingsApplier::SettingsApplier(EngineConfig running, const obs::VideoSettings& picture,
                                 std::function<EngineConfig()> load, SettingsTargets targets,
                                 std::function<void(const AppliedSettings&)> report, const MonitorLookTimes& look_times)
    : load_{std::move(load)}
    , targets_{std::move(targets)}
    , report_{std::move(report)}
    , look_times_{look_times}
    , running_{running}
    , picture_{picture}
    , wanted_{std::move(running)}
    , size_watch_{look_times.settle_time}
    , following_{wanted_.output_size_follows_monitor}
    // started once everything it uses exists
    , thread_{[this](std::stop_token stop) { run(stop); }}
{
}

// a setting that waits, needs a restart or failed isn't in running_, so it counts as changed again. a
// size that was refused is tried again too
AppliedSettings SettingsApplier::apply()
{
    const std::lock_guard lock{apply_mutex_};
    wanted_ = load_();
    const std::vector<std::string> changed = config::changed_keys(running_, wanted_);
    AppliedSettings result;
    refused_size_.reset();
    apply_live(changed, result);
    apply_with_buffer_restart(changed, result);
    update_following();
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

// all of them at once, so the buffer starts over only once. it doesn't for settings that leave the
// picture as it is, as the footage would be dropped for nothing
void SettingsApplier::apply_with_buffer_restart(const std::vector<std::string>& changed, AppliedSettings& result)
{
    std::vector<std::string> keys;
    std::copy_if(changed.begin(), changed.end(), std::back_inserter(keys),
                 [](const std::string& key) { return is_one_of(key, kBufferRestartKeys); });
    const bool waited = std::exchange(waiting_, false);
    const EngineConfig next = with_buffer_settings(running_, wanted_);
    const obs::VideoSettings picture = picture_for(next);
    if (keys.empty()) {
        // what is left is a size of the monitor that waited, or of one these settings chose. any other
        // is left to follow_monitor
        if (picture != picture_ && (waited || is_one_of("monitor_id", result.applied))) {
            restart_buffer(next, picture, {kFollowKey}, result);
        }
        return;
    }
    const bool only_size =
        std::all_of(keys.begin(), keys.end(), [](const std::string& key) { return is_one_of(key, kSizeKeys); });
    if (only_size && picture == picture_) {
        running_ = next;
        result.applied.insert(result.applied.end(), keys.begin(), keys.end());
        return;
    }
    restart_buffer(next, picture, keys, result);
}

// a size that waits for a recording is left to its end
void SettingsApplier::follow_monitor(bool chosen, AppliedSettings& result)
{
    if (!running_.output_size_follows_monitor || waiting_) {
        return;
    }
    const obs::VideoSettings picture = picture_for(running_);
    const core::PictureSize size = size_of(picture);
    const bool settled = size_watch_.look(size, size_of(picture_), SizeChangeWatch::Clock::now());
    if (picture == picture_ || (!chosen && (!settled || size == refused_size_))) {
        return;
    }
    restart_buffer(running_, picture, {kFollowKey}, result);
}

// what the config says stays apart from the picture that is made of it, or the monitor's size would
// look like a changed setting
void SettingsApplier::restart_buffer(const EngineConfig& next, const obs::VideoSettings& picture,
                                     const std::vector<std::string>& keys, AppliedSettings& result)
{
    EngineConfig recorded = next;
    recorded.video = picture;
    const core::BufferRestart restart = targets_.restart_buffer(recorded);
    if (restart.refused_for_recording) {
        waiting_ = true;
        result.waiting = keys;
        return;
    }
    result.buffer_restarted = restart.restarted;
    if (restart.change_problem.empty()) {
        running_ = next;
        picture_ = picture;
        result.applied.insert(result.applied.end(), keys.begin(), keys.end());
    } else {
        refused_size_ = size_of(picture);
        for (const std::string& key : keys) {
            result.problems.push_back({key, restart.change_problem});
        }
    }
    if (!restart.arm_problem.empty()) {
        result.problems.push_back({"", "clipping couldn't start again: " + restart.arm_problem});
    }
}

// a monitor that is gone may come back, so the size it had is kept meanwhile
obs::VideoSettings SettingsApplier::picture_for(const EngineConfig& config) const
{
    obs::VideoSettings picture = config.video;
    if (!config.output_size_follows_monitor) {
        return picture;
    }
    std::optional<core::PictureSize> size = targets_.monitor_size();
    if (!size && running_.output_size_follows_monitor) {
        size = size_of(picture_);
    }
    if (size) {
        picture.width = size->width;
        picture.height = size->height;
    }
    return picture;
}

// only notes it: the engine's events wait while a listener runs
void SettingsApplier::on_recording_stopped(const core::RecordingInfo& /*recording*/, core::StopReason /*reason*/)
{
    {
        const std::lock_guard lock{wake_mutex_};
        recording_ended_ = true;
    }
    wake_.notify_all();
}

// only notes it, too
void SettingsApplier::on_monitor_changed(const std::string& /*id*/)
{
    {
        const std::lock_guard lock{wake_mutex_};
        monitor_chosen_ = true;
    }
    wake_.notify_all();
}

// the thread sleeps for good while there is nothing to follow
void SettingsApplier::update_following()
{
    {
        const std::lock_guard lock{wake_mutex_};
        following_ = running_.output_size_follows_monitor;
    }
    wake_.notify_all();
}

// a recording that ends while settings are being applied is noted before the lock is free, so what
// that leaves waiting is still found here. another recording that began meanwhile makes it wait again
void SettingsApplier::run(std::stop_token stop)
{
    std::unique_lock wake_lock{wake_mutex_};
    while (!stop.stop_requested()) {
        if (following_) {
            wake_.wait_for(wake_lock, stop, look_times_.between_looks,
                           [this] { return recording_ended_ || monitor_chosen_ || !following_; });
        } else {
            wake_.wait(wake_lock, stop, [this] { return recording_ended_ || monitor_chosen_ || following_; });
        }
        if (stop.stop_requested()) {
            return;
        }
        const bool recording_ended = std::exchange(recording_ended_, false);
        const bool monitor_chosen = std::exchange(monitor_chosen_, false);
        wake_lock.unlock();
        AppliedSettings result;
        {
            const std::lock_guard lock{apply_mutex_};
            if (recording_ended && waiting_) {
                apply_with_buffer_restart(config::changed_keys(running_, wanted_), result);
                update_following();
            } else {
                follow_monitor(monitor_chosen, result);
            }
        }
        if (!result.empty() && result.waiting.empty()) {
            report_(result);
        }
        wake_lock.lock();
    }
}

} // namespace sentiment::app

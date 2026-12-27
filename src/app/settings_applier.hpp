// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "app/size_change_watch.hpp"
#include "config/engine_config.hpp"
#include "core/applied_settings.hpp"
#include "core/engine_listener.hpp"
#include "core/engine_types.hpp"
#include "core/picture_size.hpp"
#include "core/save_sound.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace sentiment::app {

// how the parts of a running engine take a new setting. each one throws a std::exception whose
// message is safe to show the user when it can't, and what was in use then stays in use
struct SettingsTargets {
    std::function<void(const std::filesystem::path&)> set_clip_directory;
    std::function<void(const std::filesystem::path&)> set_recordings_directory;
    std::function<void(std::uint32_t kbps)> set_video_bitrate;
    std::function<void(bool on)> set_noise_reduction;
    std::function<void(core::SaveSound)> set_save_sound;
    std::function<void(const std::string&)> set_save_clip_hotkey;
    std::function<void(const std::string& id)> select_monitor;
    std::function<void(core::AudioKind, const std::string& id)> select_audio_device;
    // changes the picture, the encoders and the buffer's length to what the config says, starting the
    // replay buffer over; does nothing while a recording runs. its problems are in the result. the
    // config's video is the picture to record, whether or not its size follows the monitor
    std::function<core::BufferRestart(const config::EngineConfig&)> restart_buffer;
    // the size to record the captured monitor at now; nothing if there is none, or it isn't there
    std::function<std::optional<core::PictureSize>()> monitor_size;
};

// when the size of the captured monitor is looked at, while the picture follows it
struct MonitorLookTimes {
    std::chrono::milliseconds between_looks{1000};
    // how long a changed size has to stay before the replay buffer starts over for it
    std::chrono::milliseconds settle_time{5000};
};

// brings a running engine in line with its settings file. it knows which settings can change at
// once, which need the replay buffer to start over (they wait for a recording to end), and which
// are only read when the engine starts. it also keeps the picture at the size of the captured monitor,
// if the settings say so. listens to the engine to hear when a recording ends or another monitor is
// chosen. safe to use from any thread
class SettingsApplier final : public core::EngineListener {
public:
    // running is what the engine was started with, and picture what it records, whose size may be the
    // monitor's; load reads the settings file, and throws if it can't be used. report gets what became
    // of settings that waited and of a monitor's changed size, from a thread of its own
    SettingsApplier(config::EngineConfig running, const obs::VideoSettings& picture,
                    std::function<config::EngineConfig()> load, SettingsTargets targets,
                    std::function<void(const core::AppliedSettings&)> report, const MonitorLookTimes& look_times = {});

    // waits for settings that are being applied; those still waiting for a recording are dropped, as
    // the next start reads them
    ~SettingsApplier() override = default;

    SettingsApplier(const SettingsApplier&) = delete;
    SettingsApplier& operator=(const SettingsApplier&) = delete;

    // reads the file and uses what changed since the last time. may block while the buffer starts
    // over. throws what load throws, and then nothing changed
    core::AppliedSettings apply();

    // wakes the thread that applies what waited
    void on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason) override;

    // wakes the thread that looks at the monitor's size
    void on_monitor_changed(const std::string& id) override;

private:
    // the thread's loop: applies what waits each time a recording ends, and looks at the monitor's size
    // while the picture follows it
    void run(std::stop_token stop);

    // uses the changed settings that need no more than a call
    void apply_live(const std::vector<std::string>& changed, core::AppliedSettings& result);

    // uses the changed settings that the buffer starts over for, or leaves them waiting
    void apply_with_buffer_restart(const std::vector<std::string>& changed, core::AppliedSettings& result);

    // goes to the size of the captured monitor if the picture follows it: at once after another one was
    // chosen, else once its size is there to stay
    void follow_monitor(bool chosen, core::AppliedSettings& result);

    // starts the buffer over with this config and picture, or leaves the settings with these keys waiting
    void restart_buffer(const config::EngineConfig& next, const obs::VideoSettings& picture,
                        const std::vector<std::string>& keys, core::AppliedSettings& result);

    // the picture to record with this config
    obs::VideoSettings picture_for(const config::EngineConfig& config) const;

    // tells the thread whether there is a monitor to look at
    void update_following();

    std::function<config::EngineConfig()> load_;
    SettingsTargets targets_;
    std::function<void(const core::AppliedSettings&)> report_;

    const MonitorLookTimes look_times_;

    // held while settings are applied, so two callers take turns. guards those below
    std::mutex apply_mutex_;
    // what the engine uses, setting by setting
    config::EngineConfig running_;
    // what is recorded: the picture of running_, or one of the monitor's size
    obs::VideoSettings picture_;
    // what the file said when it was last read
    config::EngineConfig wanted_;
    bool waiting_ = false;
    SizeChangeWatch size_watch_;
    // a size of the monitor that couldn't be used, so it isn't tried again and again
    std::optional<core::PictureSize> refused_size_;

    // what happened since the thread last looked, and whether it has a monitor to look at. has a lock of
    // its own, as a listener may not wait for settings that are being applied
    std::mutex wake_mutex_;
    std::condition_variable_any wake_;
    bool recording_ended_ = false;
    bool monitor_chosen_ = false;
    bool following_ = false;
    // last member: it uses the others, so it starts last and is stopped and joined first
    std::jthread thread_;
};

} // namespace sentiment::app

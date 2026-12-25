// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "config/engine_config.hpp"
#include "core/applied_settings.hpp"
#include "core/engine_listener.hpp"
#include "core/engine_types.hpp"
#include "core/save_sound.hpp"

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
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
    // replay buffer over; does nothing while a recording runs. its problems are in the result
    std::function<core::BufferRestart(const config::EngineConfig&)> restart_buffer;
};

// brings a running engine in line with its settings file. it knows which settings can change at
// once, which need the replay buffer to start over (they wait for a recording to end), and which
// are only read when the engine starts. listens to the engine to hear when a recording ends. safe
// to use from any thread
class SettingsApplier final : public core::EngineListener {
public:
    // running is what the engine was started with; load reads the settings file, and throws if it
    // can't be used. report gets what became of settings that waited, from a thread of its own
    SettingsApplier(config::EngineConfig running, std::function<config::EngineConfig()> load, SettingsTargets targets,
                    std::function<void(const core::AppliedSettings&)> report);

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

private:
    // the thread's loop: applies what waits each time a recording ends
    void run(std::stop_token stop);

    // uses the changed settings that need no more than a call
    void apply_live(const std::vector<std::string>& changed, core::AppliedSettings& result);

    // uses the changed settings that the buffer starts over for, or leaves them waiting
    void apply_with_buffer_restart(const std::vector<std::string>& changed, core::AppliedSettings& result);

    std::function<config::EngineConfig()> load_;
    SettingsTargets targets_;
    std::function<void(const core::AppliedSettings&)> report_;

    // held while settings are applied, so two callers take turns. guards the four below
    std::mutex apply_mutex_;
    // what the engine uses, setting by setting
    config::EngineConfig running_;
    // what the file said when it was last read
    config::EngineConfig wanted_;
    bool waiting_ = false;

    // whether a recording ended since the thread last looked. has a lock of its own, as a listener
    // may not wait for settings that are being applied
    std::mutex ended_mutex_;
    std::condition_variable_any ended_wake_;
    bool recording_ended_ = false;
    // last member: it uses the others, so it starts last and is stopped and joined first
    std::jthread thread_;
};

} // namespace sentiment::app

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/divided_sound.hpp"

#include "obs/sound_mixer.hpp"
#include "platform/audio_devices.hpp"
#include "platform/process.hpp"

#include <obs.h>

#include <algorithm>
#include <utility>

namespace sentiment::obs {

namespace {

// how old the list of processes may get while nobody new plays sound. it takes longer to make than
// that of the players
constexpr std::chrono::seconds kProcessesDelay{2};

// a source of this type; the capture is empty until it is started
struct DividedSoundSource {
    obs_source_t* source = nullptr;
    std::unique_ptr<ProcessSoundCapture> capture;
};

} // namespace

// the first look is made when a source asks
DividedSound::DividedSound(std::vector<std::string> programs, std::string device_id)
    : programs_{std::move(programs)}
    , device_id_{std::move(device_id)}
{
    scene_.programs = programs_;
    scene_.own = platform::current_process_id();
}

// this process is left out either way
WantedSound DividedSound::desktop()
{
    const std::lock_guard lock{mutex_};
    update();
    return whole_ ? WantedSound{ProcessSound::all_but, {scene_.own}} : WantedSound{ProcessSound::only, plan_.desktop};
}

// nothing while the desktop audio has it
WantedSound DividedSound::program(std::size_t index)
{
    const std::lock_guard lock{mutex_};
    update();
    return {ProcessSound::only, whole_ ? std::vector<std::uint32_t>{} : plan_.programs.at(index)};
}

// the next look finds out whether it only ended
void DividedSound::refuse(std::uint32_t process_id)
{
    const std::lock_guard lock{mutex_};
    refused_.insert(process_id);
    processes_at_ = {};
    players_at_ = {};
}

// takes effect at the next look
void DividedSound::set_target(std::uint32_t process_id)
{
    const std::lock_guard lock{mutex_};
    if (scene_.target != process_id) {
        scene_.target = process_id;
        processes_at_ = {};
        players_at_ = {};
    }
}

// a process that played once is captured until it ends, so what it plays next is there from its start
void DividedSound::update()
{
    const Clock::time_point now = Clock::now();
    // a little less, so a source that asks right on time gets a new look
    if (now - players_at_ < kLookDelay * 9 / 10) {
        return;
    }
    players_at_ = now;
    const auto players = platform::list_sound_players(device_id_);
    if (!players) {
        if (!std::exchange(warned_, true)) {
            blog(LOG_WARNING, "Windows can't say which programs play sound: until it can, the desktop audio has all of "
                              "it, and the programs' tracks are silent");
        }
        whole_ = true;
        processes_at_ = {};
        return;
    }
    const auto known = [this](std::uint32_t id) {
        return std::find(scene_.players.begin(), scene_.players.end(), id) != scene_.players.end();
    };
    const bool new_steady = steady_.look(*players, now);
    const bool all_known = std::all_of(players->begin(), players->end(),
                                       [&known](const platform::SoundPlayerProcess& player) { return known(player.id); });
    if (now - processes_at_ < kProcessesDelay && all_known && !new_steady) {
        return;
    }
    processes_at_ = now;
    std::vector<platform::ProcessInfo> processes = platform::list_processes();
    const auto runs = [&processes](std::uint32_t id) {
        return std::any_of(processes.begin(), processes.end(),
                           [id](const platform::ProcessInfo& process) { return process.id == id; });
    };
    for (const platform::SoundPlayerProcess& player : *players) {
        if (!known(player.id)) {
            scene_.players.push_back(player.id);
        }
    }
    std::erase_if(scene_.players, [&runs](std::uint32_t id) { return !runs(id); });
    steady_.forget_ended(runs);
    scene_.steady = steady_.ids();
    std::erase_if(refused_, [&runs](std::uint32_t id) { return !runs(id); });
    scene_.processes = std::move(processes);
    // who started whom decides what is captured, so that has to be true
    forget_false_starters(scene_, platform::started_before);
    plan_ = plan_sound(scene_);
    scene_.found = plan_.found;
    const bool whole = scene_.processes.empty() || !refused_.empty() || plan_.desktop.size() > SoundMixer::kMaxInputs;
    if (whole && !std::exchange(warned_, true)) {
        blog(LOG_WARNING, "the sound can't be divided now (%zu processes refused, %zu to capture): the desktop audio "
                          "has all of it, and the programs' tracks are silent",
             refused_.size(), plan_.desktop.size());
    }
    whole_ = whole;
}

// libobs copies the description; its callbacks are C, so nothing may be thrown through them
void register_divided_sound_source()
{
    obs_source_info info{};
    info.id = kDividedSoundSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
    info.get_name = [](void*) { return "Sound of some programs"; };
    info.create = [](obs_data_t*, obs_source_t* source) -> void* {
        try {
            return new DividedSoundSource{.source = source};
        } catch (...) {
            return nullptr;
        }
    };
    info.destroy = [](void* data) { delete static_cast<DividedSoundSource*>(data); };
    obs_register_source(&info);
}

// the capture keeps the division alive
void start_divided_sound(obs_source* source, std::shared_ptr<DividedSound> sound, std::optional<std::size_t> program)
{
    SoundChoice choice{
        .find = [sound, program] { return program ? sound->program(*program) : sound->desktop(); },
        .look_delay = DividedSound::kLookDelay,
        .refused = [sound](std::uint32_t process_id) { sound->refuse(process_id); },
    };
    auto* data = static_cast<DividedSoundSource*>(obs_obj_get_data(source));
    data->capture = std::make_unique<ProcessSoundCapture>(source, obs_source_get_name(source), std::move(choice));
}

} // namespace sentiment::obs

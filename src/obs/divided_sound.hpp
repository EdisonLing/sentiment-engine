// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/app_audio.hpp"
#include "obs/process_sound_capture.hpp"
#include "platform/processes.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

struct obs_source;

namespace sentiment::obs {

// decides which source captures which process, for programs with a track of their own and a desktop
// audio that has everything else. one for all those sources, so that no sound is in two tracks: the
// captures aren't in step, and a program in two of them is heard as an echo. Windows can leave out one
// program only, so the desktop audio is every other process that plays sound, added up.
// if that fails, or can't be told, the desktop audio has the whole PC's sound and the programs' tracks
// are silent, so nothing is missing from a clip. safe to use from any thread
class DividedSound {
public:
    // how often the sources ask. a program that starts to play is missed until then
    static constexpr std::chrono::milliseconds kLookDelay{200};

    // for these programs, by file name. the desktop audio is of this device's players, or of those of
    // every device if empty
    DividedSound(std::vector<std::string> programs, std::string device_id);

    // what the desktop audio has now
    WantedSound desktop();

    // what the track of this program has now
    WantedSound program(std::size_t index);

    // Windows can't capture the process, so the sound isn't divided as long as that runs
    void refuse(std::uint32_t process_id);

    // the program that is captured in the picture, 0 for none; its sound is never given up to divide
    void set_target(std::uint32_t process_id);

private:
    using Clock = std::chrono::steady_clock;

    // looks again if the last look is too old; the lock must be held
    void update();

    const std::vector<std::string> programs_;
    const std::string device_id_;
    std::mutex mutex_;
    Clock::time_point players_at_{};
    Clock::time_point processes_at_{};
    SoundScene scene_;
    SteadyPlayers steady_;
    SoundPlan plan_;
    std::set<std::uint32_t> refused_;
    // the whole PC's sound in the desktop audio, and none in the others
    bool whole_ = true;
    bool warned_ = false;
};

// the libobs id of a source of one part of a divided sound, silent until it is started
inline constexpr const char* kDividedSoundSourceId = "sentiment_divided_sound";

// makes the source known to libobs, which must be running; once per libobs start
void register_divided_sound_source();

// has a source of that type capture the desktop audio, or a program by its place in the list
void start_divided_sound(obs_source* source, std::shared_ptr<DividedSound> sound, std::optional<std::size_t> program);

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/encoder_set.hpp"
#include "platform/audio_devices.hpp"
#include "platform/processes.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::obs {

// the programs whose sound gets a track of its own, in the order of the tracks: none when the audio
// isn't in separate tracks
std::vector<std::string> app_tracks(const EncoderSettings& settings);

// what the first track is called. beside tracks for programs it has another name, by which readers of
// the file know that those repeat nothing of it
const char* desktop_track_title(const EncoderSettings& settings);

// what a program's track is called: its file name without the .exe
std::string app_track_title(const std::string& program);

// which process to capture for a program that is named by its file name, together with those it
// started. programs often run as several processes, of which any may play the sound, so it is the one
// that wasn't started by another of that name. with several of those the current one is kept, or else
// the first is taken. empty if the program isn't running
std::optional<std::uint32_t> choose_app_process(const std::vector<platform::ProcessInfo>& processes,
                                                const std::string& program,
                                                std::optional<std::uint32_t> current = std::nullopt);

// tells the processes that really play, as a game does, from those that make a short sound now and then,
// as a launcher or the shell does
class SteadyPlayers {
public:
    using Clock = std::chrono::steady_clock;

    // how long a process has to play without a break
    static constexpr std::chrono::seconds kSteady{2};

    // takes who has a device open now; true if one was added to the steady ones. asked several times a
    // second
    bool look(const std::vector<platform::SoundPlayerProcess>& players, Clock::time_point now);

    // forgets those that don't run any more
    void forget_ended(const std::function<bool(std::uint32_t)>& runs);

    // those that played for that long once, until they end
    const std::vector<std::uint32_t>& ids() const { return ids_; }

private:
    // since when each of the others plays
    std::map<std::uint32_t, Clock::time_point> since_;
    std::vector<std::uint32_t> ids_;
};

// what is known when the sound of the PC is divided into tracks
struct SoundScene {
    std::vector<platform::ProcessInfo> processes;
    // the processes that play sound, or did
    std::vector<std::uint32_t> players;
    // those of them that played for a while, as in SteadyPlayers
    std::vector<std::uint32_t> steady;
    // the programs with a track of their own, by file name
    std::vector<std::string> programs;
    // the process each of them was found by the last time, as in choose_app_process
    std::vector<std::optional<std::uint32_t>> found;
    // the engine, whose own sound is in no track
    std::uint32_t own = 0;
    // the program that is captured in the picture, 0 for none. its sound is never given up
    std::uint32_t target = 0;
};

// which processes to capture for each track. a capture has a process and those it started itself
struct SoundPlan {
    std::vector<std::uint32_t> desktop;
    // for each program, the nearest first; empty if it isn't running
    std::vector<std::vector<std::uint32_t>> programs;
    // what each program was found by
    std::vector<std::optional<std::uint32_t>> found;
};

// ids are used again, and a process keeps that of its starter after that ended, so another program can
// seem to have started it. takes such starters away from every process that the plan depends on: those
// that play, the engine, the chosen programs, and all that started them. the function says whether its
// first process was there before its second
void forget_false_starters(SoundScene& scene,
                           const std::function<bool(std::uint32_t, std::uint32_t)>& started_before);

// divides the sound so that each process is heard in one track: in that of the nearest program above
// it, or else in the desktop audio. only the engine itself is in none, and not what it started.
// a process that started one of another track can't be captured without that one. if it only makes a
// short sound now and then, as the shell or a launcher does, it is left out. if it really plays, it is
// captured all the same: a game without its sound is worse than the other one's first process in two
// tracks. of the target it is known from the start, and a program it started stays with it
SoundPlan plan_sound(const SoundScene& scene);

} // namespace sentiment::obs

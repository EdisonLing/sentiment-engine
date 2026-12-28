// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/encoder_set.hpp"
#include "platform/processes.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::obs {

// the programs whose sound gets a track of its own, in the order of the tracks: none when the audio
// isn't in separate tracks
std::vector<std::string> app_tracks(const EncoderSettings& settings);

// what a program's track is called: its file name without the .exe
std::string app_track_title(const std::string& program);

// which process to capture for a program that is named by its file name, together with those it
// started. programs often run as several processes, of which any may play the sound, so it is the one
// that wasn't started by another of that name. with several of those the current one is kept, or else
// the first is taken. empty if the program isn't running
std::optional<std::uint32_t> choose_app_process(const std::vector<platform::ProcessInfo>& processes,
                                                const std::string& program,
                                                std::optional<std::uint32_t> current = std::nullopt);

// which processes to capture so that all sound of the program is there once, given what this named the
// last time. a capture has a process and those it started itself, so it is the one of
// choose_app_process, those started by the ones it started, and so on by every second step; the
// nearest first. empty if the program isn't running
std::vector<std::uint32_t> choose_app_processes(const std::vector<platform::ProcessInfo>& processes,
                                                const std::string& program,
                                                const std::vector<std::uint32_t>& current = {});

} // namespace sentiment::obs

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

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <filesystem>
#include <optional>

namespace sentiment::obs {

// the length of the video in an MP4 file, from the movie header (mvhd box) of its moov box.
// returns nothing if the file can't be read, isn't an MP4, has no movie header, or the header
// says the length is unknown (a fragmented file that isn't finalized)
std::optional<std::chrono::milliseconds> read_mp4_duration(const std::filesystem::path& path);

} // namespace sentiment::obs

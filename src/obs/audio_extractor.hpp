// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>

namespace sentiment::obs {

// copies the first audio track of the media file into a new M4A file, without re-encoding it, so
// the sound is exactly the same. the M4A is written to a temporary name and checked (one audio
// track with every packet of the original) before it takes the final name, so a file at the
// audio path is always complete. nothing is left behind on failure. throws std::runtime_error
// with the reason if the media file can't be read, has no audio track, or the M4A can't be written
void extract_audio(const std::filesystem::path& media, const std::filesystem::path& audio);

} // namespace sentiment::obs

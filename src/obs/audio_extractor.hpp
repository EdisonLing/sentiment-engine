// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>

namespace sentiment::obs {

// copies every audio track of the media file into a new M4A file, without re-encoding them, so
// the sound is exactly the same. the M4A is written to a temporary name and checked (the same audio
// tracks with every packet of the original) before it takes the final name, so a file at the
// audio path is always complete. nothing is left behind on failure. throws std::runtime_error
// with the reason if the media file can't be read, has no audio track, or the M4A can't be written
void extract_audio(const std::filesystem::path& media, const std::filesystem::path& audio);

// replaces the media file with an M4A of its audio next to it (same name, .m4a): extracts, then
// deletes the media file, and returns the M4A's path. if the extraction fails the media file stays
// and its path is returned, with a warning in libobs's log, so the footage is never lost
std::filesystem::path replace_media_with_audio(const std::filesystem::path& media);

} // namespace sentiment::obs

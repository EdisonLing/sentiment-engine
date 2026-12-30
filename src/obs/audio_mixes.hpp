// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>

namespace sentiment::obs {

// the libobs audio mixes the sources feed and the encoders read. every source feeds the combined
// one and its own, and libobs only mixes those an encoder reads
inline constexpr std::size_t kCombinedMix = 0;
inline constexpr std::size_t kDesktopAudioMix = 1;
inline constexpr std::size_t kMicrophoneMix = 2;

// the mixes after those are for the programs with a track of their own, whose sound is only in there
// (the desktop audio has it too). libobs has six mixes
inline constexpr std::size_t kFirstAppMix = 3;
inline constexpr std::size_t kMaxAppTracks = 3;

} // namespace sentiment::obs

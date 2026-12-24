// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace sentiment::obs {

// the libobs id of a source of everything Windows plays, on every output device, except the sound
// of this process and the ones it started. libobs's own desktop audio source can't leave a program
// out
inline constexpr const char* kDesktopSoundSourceId = "sentiment_desktop_sound";

// makes the source known to libobs, which must be running; once per libobs start
void register_desktop_sound_source();

// whether this Windows can leave a program's sound out (Windows 10 version 2004 and later). asks
// Windows, so it takes a few milliseconds
bool desktop_sound_source_available();

} // namespace sentiment::obs

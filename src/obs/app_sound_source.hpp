// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace sentiment::obs {

// the libobs id of a source of what one program plays, on every output device. silent while the
// program isn't running, and it finds the program again when it starts. needs a Windows that can
// capture one program's sound (Windows 10 version 2004 and later); on others it stays silent
inline constexpr const char* kAppSoundSourceId = "sentiment_app_sound";

// its setting: the file name of the program, such as Discord.exe. it is read once, when the source is
// created
inline constexpr const char* kAppSoundProgram = "program";

// makes the source known to libobs, which must be running; once per libobs start
void register_app_sound_source();

} // namespace sentiment::obs

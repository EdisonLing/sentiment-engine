// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <string_view>

namespace sentiment::obs {

// the name of a clip of this app (UTF-8), as the format libobs fills in with the time when it
// writes the clip: "Elden-Ring__2026-12-23__14-05-09". "__" only ever parts the name, the date and
// the time, so a reader can split them again. what a file name can't hold is left out, and a clip
// of no app is a "Desktop" one
std::string clip_name_format(std::string_view app_name);

} // namespace sentiment::obs

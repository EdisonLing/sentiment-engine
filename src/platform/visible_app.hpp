// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <string>

namespace sentiment::platform {

// the name of the app a person sees on this monitor (an id from list_monitors): the one they are
// using if its window is there, otherwise the one whose window is on top. empty if only the desktop
// shows or the PC is locked. for an id that isn't there, any monitor counts. Sentiment's own programs are passed over,
// so asking from their window names what is behind it. reads no window title, as those hold page
// and document names
std::string visible_app_name(const std::string& monitor_id);

// what a program calls itself, as Task Manager shows it: the description in its file, else its
// product name, else the file's name. never with the file's extension
std::string program_display_name(const std::filesystem::path& program);

} // namespace sentiment::platform

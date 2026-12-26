// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace sentiment::platform {

// a window handle (HWND) as a number, so this header doesn't need <windows.h>; 0 for none
using WindowHandle = std::uint64_t;

// how a window is told apart from others, all UTF-8
struct WindowNames {
    std::string title;
    // the name of its window class
    std::string class_name;
    // the file name of the program that owns it
    std::string program;
};

// what a window is doing at the moment
struct WindowState {
    // also true on another virtual desktop, where it is as much out of sight
    bool minimized = false;
    // whether it is the one in use, or belongs to the program that is
    bool in_use = false;
};

// the state of the window, or nothing if it is closed or hidden
std::optional<WindowState> window_state(WindowHandle window);

// the names of the window; those that Windows won't tell are empty
WindowNames window_names(WindowHandle window);

// the id of the process that owns the window, or 0 if it is closed. for a Store app that is the
// Windows program that frames it
std::uint32_t window_owner(WindowHandle window);

// the window a person would call the program's: the largest one it shows, else one that is
// minimized; 0 if it has none
WindowHandle main_window_of(std::uint32_t process_id);

// the id of the monitor that shows most of the window (platform::MonitorInfo::id); empty if none does
std::string monitor_of_window(WindowHandle window);

// whether the program in use has the screen to itself (exclusive full screen), where Windows may
// not give out the picture of its window
bool screen_is_taken_over();

} // namespace sentiment::platform

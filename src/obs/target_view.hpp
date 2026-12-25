// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <optional>

namespace sentiment::obs {

// what the picture shows while a window is captured
enum class View {
    // the window alone, black where it has no picture (as while it is minimized)
    window,
    // the window over the chosen monitor, which shows until the window has a picture
    window_over_monitor,
    // the monitor the window is on, which a program in exclusive full screen has to itself
    windows_monitor,
};

// what a look at the captured window found
struct WindowSighting {
    // false between two windows of a program, e.g. while a game changes its display mode
    bool open = false;
    bool minimized = false;
    // whether it is in use and has the screen to itself (exclusive full screen)
    bool takes_over_screen = false;
    // whether its capture has a picture to show
    bool has_picture = false;
};

// decides what the picture shows, from regular looks at the captured window. the desktop behind a
// window is private, so once the window was seen the monitor stays out of the picture, but not
// forever: a window that can't be captured must not leave black clips. pure logic, no threads
class TargetView {
public:
    using Clock = std::chrono::steady_clock;

    // how long a window that was seen may have no picture before the monitor stands in for it
    static constexpr std::chrono::seconds kPatience{2};

    // what to show, given what was found at this time
    View look(const WindowSighting& sighting, Clock::time_point now);

private:
    // the window had a picture, and not too long ago
    bool seen_ = false;
    // since when there has been no picture although there should be one
    std::optional<Clock::time_point> missing_since_;
};

} // namespace sentiment::obs

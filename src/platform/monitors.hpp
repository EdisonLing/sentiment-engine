// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

namespace sentiment::platform {

// a rectangle of the desktop, in pixels as this process sees them (real ones when DPI aware)
struct DesktopArea {
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;

    bool operator==(const DesktopArea&) const = default;
};

// a monitor that is part of the desktop
struct MonitorInfo {
    // the Windows device interface path (UTF-8), which stays the same when monitors are plugged
    // in or out; the device name (\.\DISPLAY1) where Windows gives no path. libobs uses the same
    std::string id;
    // the name the monitor gives itself, e.g. its model; may be empty
    std::string name;
    // the whole screen
    DesktopArea bounds;
    // the screen without the task bar
    DesktopArea work_area;
    bool primary = false;
};

// every monitor on the desktop, in Windows's order, which is also libobs's
std::vector<MonitorInfo> list_monitors();

} // namespace sentiment::platform

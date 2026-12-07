// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/badge_image.hpp"
#include "overlay/overlay_options.hpp"
#include "overlay/overlay_state.hpp"
#include "platform/monitors.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::overlay {

// where the indicator goes: the work area (the screen without the taskbar) of the monitor the
// options name, otherwise of the captured one, otherwise (it is unknown or unplugged) of the
// primary one. throws std::runtime_error if the options name a monitor that isn't there, or there
// is no monitor at all
ScreenRect overlay_area(const std::vector<platform::MonitorInfo>& monitors, const OverlayOptions& options,
                        const std::string& captured_id);

// the whole screen of the monitor overlay_area picks; throws like it
ScreenRect overlay_monitor(const std::vector<platform::MonitorInfo>& monitors, const OverlayOptions& options,
                           const std::string& captured_id);

// the indicator on the screen: a small window that stays on top, lets every mouse click and key
// go to whatever is under it, never takes the focus or a place in the task bar or Alt+Tab, and is
// left out of screen captures (unless the options ask for it), so it never appears in the user's own clips. it shows over normal
// and borderless-windowed programs, not over games in exclusive full screen. it belongs to the
// thread that made it, which must run a message loop; GDI+ must be started
class OverlayWindow {
public:
    // creates the window, hidden until a badge has something to show. throws std::runtime_error
    // if Windows refuses, or the chosen monitor doesn't exist
    explicit OverlayWindow(const OverlayOptions& options);

    // destroys the window
    ~OverlayWindow();

    OverlayWindow(const OverlayWindow&) = delete;
    OverlayWindow& operator=(const OverlayWindow&) = delete;

    // moves to the captured monitor, unless the options name one; call often. the monitors are
    // looked at again when the id changes and about once a second, for a changed desktop. the
    // new place is used by the next show()
    void follow(const std::string& captured_id);

    // draws the badge in its corner, or hides the window if it has nothing to show. a badge that
    // is already on the screen costs nothing
    void show(const Badge& badge);

    // the Windows handle (an HWND), for tests
    void* native_handle() const { return window_; }

private:
    OverlayOptions options_;
    ScreenRect area_;
    std::string followed_;
    std::chrono::steady_clock::time_point looked_{};
    double scale_ = 1;
    void* window_ = nullptr;
    std::optional<Badge> shown_;
};

} // namespace sentiment::overlay

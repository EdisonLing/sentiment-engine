// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/badge_image.hpp"
#include "overlay/overlay_options.hpp"
#include "overlay/overlay_state.hpp"

#include <optional>

namespace sentiment::overlay {

// the work area (the screen without the taskbar) of the monitor the options choose; throws
// std::runtime_error if there is no such monitor
ScreenRect monitor_work_area(const OverlayOptions& options);

// the indicator on the screen: a small window that stays on top, lets every mouse click and key
// go to whatever is under it, never takes the focus or a place in the task bar or Alt+Tab, and is
// left out of screen captures, so it never appears in the user's own clips. it shows over normal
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

    // draws the badge in its corner, or hides the window if it has nothing to show. a badge that
    // is already on the screen costs nothing
    void show(const Badge& badge);

    // the Windows handle (an HWND), for tests
    void* native_handle() const { return window_; }

private:
    OverlayOptions options_;
    ScreenRect area_;
    double scale_ = 1;
    void* window_ = nullptr;
    std::optional<Badge> shown_;
};

} // namespace sentiment::overlay

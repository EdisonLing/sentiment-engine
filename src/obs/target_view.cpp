// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/target_view.hpp"

namespace sentiment::obs {

// a minimized window has no picture to wait for, so it stays black for as long as it is
View TargetView::look(const WindowSighting& sighting, Clock::time_point now)
{
    if (sighting.open && sighting.takes_over_screen && !sighting.minimized) {
        seen_ = true;
        missing_since_.reset();
        return View::windows_monitor;
    }
    if (sighting.open && (sighting.minimized || sighting.has_picture)) {
        seen_ = true;
        missing_since_.reset();
        return View::window;
    }
    if (!missing_since_) {
        missing_since_ = now;
    }
    if (now - *missing_since_ >= kPatience) {
        seen_ = false;
    }
    return seen_ ? View::window : View::window_over_monitor;
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/overlay_options.hpp"
#include "overlay/overlay_state.hpp"

#include <cstdint>
#include <vector>

namespace sentiment::overlay {

// a picture of a badge, ready to put on the screen
struct BadgeImage {
    int width = 0;
    int height = 0;
    // one pixel per entry, rows from the top, as 0xAARRGGBB with the colours already multiplied by
    // alpha, which is what a layered window takes
    std::vector<std::uint32_t> pixels;

    // whether there is nothing to draw
    bool empty() const { return pixels.empty(); }
};

// a rectangle in screen pixels
struct ScreenRect {
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;

    bool operator==(const ScreenRect&) const = default;
};

// draws the badge: the dot (red, or light grey while paused; left out in the dark half of a flash) and the notice beside it, on
// the side facing the middle of the screen. scale enlarges everything (2 on a 4K screen). a badge
// with nothing to show gives an empty image. GDI+ must be started (see GdiplusSession)
BadgeImage render_badge(const Badge& badge, Corner corner, double scale);

// how much larger the badge is drawn on a monitor of this height, so it looks the same size on a
// 4K screen as on a 1080p one; never smaller than at 1080p
double badge_scale(int monitor_height);

// where a picture of this size goes: in the chosen corner of the area, a margin (scaled) in from
// its edges
ScreenRect badge_position(const ScreenRect& area, Corner corner, int width, int height, double scale);

// starts GDI+ for as long as it lives, which render_badge needs
class GdiplusSession {
public:
    // throws std::runtime_error if GDI+ can't start
    GdiplusSession();

    // shuts GDI+ down
    ~GdiplusSession();

    GdiplusSession(const GdiplusSession&) = delete;
    GdiplusSession& operator=(const GdiplusSession&) = delete;

private:
    std::uintptr_t token_ = 0;
};

} // namespace sentiment::overlay

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/badge_image.hpp"
#include "overlay/overlay_state.hpp"

#include <chrono>
#include <optional>

namespace sentiment::overlay {

// how one animation goes: the lines take draw to close the border, the whole border stays for hold,
// and erasing it takes draw again. a mirrored one is the same turned about the middle of the
// screen, from the top left and bottom right corners instead
struct BorderPlan {
    std::chrono::milliseconds draw;
    std::chrono::milliseconds hold;
    bool mirrored;
};

// when clipping starts
inline constexpr BorderPlan kStartBorder{std::chrono::milliseconds{800}, std::chrono::milliseconds{500}, false};

// when the engine goes away, or the overlay is closed: short, and the other way round
inline constexpr BorderPlan kExitBorder{std::chrono::milliseconds{250}, std::chrono::milliseconds{0}, true};

// the four straight pieces of the border. each has a corner it is drawn from: top and right from
// the top right corner, left and bottom from the bottom left one
enum class Edge {
    top,
    right,
    left,
    bottom,
};

// the lit part of an edge, as fractions of its length counted from the corner it is drawn from
struct Span {
    double from = 0;
    double to = 0;

    bool operator==(const Span&) const = default;
};

// the timing of the start animation: lines set off from two opposite corners, close a border
// around the screen and are erased the same way. it reads no clock: the caller passes the time
class BorderAnimation {
public:
    // plays the plan from this moment, also if it was already playing
    void start(Clock::time_point now, const BorderPlan& plan);

    // the lit part, the same for every edge; nothing before start() and once it is all erased
    std::optional<Span> lit(Clock::time_point now) const;

private:
    std::optional<Clock::time_point> started_;
    BorderPlan plan_ = kStartBorder;
};

// whether the exit animation is wanted when the overlay is asked to close: it is when the animation
// is on and an engine is there, since one that has gone has already played it
bool plays_exit_on_close(bool animation_on, bool engine_connected);

// the rectangle seen in a mirror standing in the middle of the monitor, left and right swapped
ScreenRect mirrored_in(const ScreenRect& rect, const ScreenRect& monitor);

// where the lit part of an edge is on a monitor, as a strip of this thickness inside its edge. a
// part with no length gives a rectangle with no width or no height
ScreenRect edge_rect(Edge edge, const Span& span, const ScreenRect& monitor, int thickness);

} // namespace sentiment::overlay

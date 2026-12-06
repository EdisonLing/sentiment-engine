// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/badge_image.hpp"
#include "overlay/overlay_state.hpp"

#include <chrono>
#include <optional>

namespace sentiment::overlay {

// how long the lines take to close the border, which is also how long erasing it takes, and how
// long the whole border stays before that
inline constexpr std::chrono::milliseconds kBorderDrawDuration{800};
inline constexpr std::chrono::milliseconds kBorderHoldDuration{500};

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
    // plays from this moment, also if it was already playing
    void start(Clock::time_point now);

    // the lit part, the same for every edge; nothing before start() and once it is all erased
    std::optional<Span> lit(Clock::time_point now) const;

private:
    std::optional<Clock::time_point> started_;
};

// where the lit part of an edge is on a monitor, as a strip of this thickness inside its edge. a
// part with no length gives a rectangle with no width or no height
ScreenRect edge_rect(Edge edge, const Span& span, const ScreenRect& monitor, int thickness);

} // namespace sentiment::overlay

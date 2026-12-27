// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/badge_image.hpp"
#include "overlay/overlay_state.hpp"

#include <array>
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

// the rule for every animation here: with animations off they cost nothing. they live in the overlay
// process, never the engine's, so the engine's capture and encoding can't be slowed by any of them;
// and the overlay itself makes no window, timer or work for them until one plays. what an animation
// costs is paid only while it plays, and kept small (few windows, moved and not redrawn, a timer
// only while playing). a change that breaks this is a bug, whatever it adds

// ---- everything that can be tuned about the border animations is in this block ----

// how the border looks: the white line's width and its dark edge's, in pixels on a 1080p monitor
// (larger monitors scale them), and their colours as 0xRRGGBB
inline constexpr double kBorderLineWidth = 3;
inline constexpr double kBorderShadeWidth = 1;
inline constexpr unsigned kBorderLineColour = 0xFFFFFF;
inline constexpr unsigned kBorderShadeColour = 0x28282C;

// when the engine is reached
inline constexpr BorderPlan kStartBorder{std::chrono::milliseconds{800}, std::chrono::milliseconds{500}, false};

// when the engine goes away, or the overlay is closed: short, and the other way round
inline constexpr BorderPlan kExitBorder{std::chrono::milliseconds{250}, std::chrono::milliseconds{0}, true};

// when the recorded display is switched: the border takes this long to glide to the new monitor,
// stays whole there for the hold, then is erased into the corners over the erase time, as the
// start animation is
inline constexpr std::chrono::milliseconds kSlideDuration{500};
inline constexpr std::chrono::milliseconds kSlideHold{100};
inline constexpr std::chrono::milliseconds kSlideErase{400};

// how the glide speeds up and slows down: a progress from 0 to 1 in, the way covered from 0 to 1
// out. smoothstep, slow at both ends; return progress itself for a constant speed
double slide_easing(double progress);

// ---- end of the tuning block ----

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

// a border that glides from one monitor to another, as it is when the recorded display changes, and
// is erased there into the corners. it reads no clock: the caller passes the time
class BorderSlide {
public:
    // glides from this moment, also if it was already gliding
    void start(Clock::time_point now, const ScreenRect& from, const ScreenRect& to);

    // where the whole border is while it glides and stays: speeding up and slowing down, so it
    // reads as one movement; nothing before start() and once it has stayed at the end for a moment
    std::optional<ScreenRect> frame(Clock::time_point now) const;

    // what is left of the border on the new monitor while it is erased, as for BorderAnimation;
    // nothing before that or once it is gone
    std::optional<Span> erased(Clock::time_point now) const;

    // the monitor it glides to
    const ScreenRect& destination() const { return to_; }

private:
    std::optional<Clock::time_point> started_;
    ScreenRect from_;
    ScreenRect to_;
};

// the rectangle that is this far (0 to 1) from one to the other
ScreenRect blend(const ScreenRect& from, const ScreenRect& to, double progress);

// the four strips of a border of this thickness inside the frame, in the order of Edge
std::array<ScreenRect, 4> frame_strips(const ScreenRect& frame, int thickness);

// where the lit part of an edge is on a monitor, as a strip of this thickness inside its edge. a
// part with no length gives a rectangle with no width or no height
ScreenRect edge_rect(Edge edge, const Span& span, const ScreenRect& monitor, int thickness);

} // namespace sentiment::overlay

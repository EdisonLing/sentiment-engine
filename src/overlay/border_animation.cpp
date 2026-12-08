// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/border_animation.hpp"

#include <algorithm>
#include <cmath>

namespace sentiment::overlay {

namespace {

// how much of an edge a line has covered this long after it set off
double covered(Clock::duration since, std::chrono::milliseconds draw)
{
    const double fraction = std::chrono::duration<double>(since) / std::chrono::duration<double>(draw);
    return std::clamp(fraction, 0.0, 1.0);
}

// the pixel a fraction of a length reaches
int pixels(double fraction, int length)
{
    return static_cast<int>(std::lround(fraction * length));
}

} // namespace

// keeps the moment it set off
void BorderAnimation::start(Clock::time_point now, const BorderPlan& plan)
{
    started_ = now;
    plan_ = plan;
}

// the head draws, and once the border has been whole for a while the tail erases
std::optional<Span> BorderAnimation::lit(Clock::time_point now) const
{
    const auto erase_after = plan_.draw + plan_.hold;
    if (!started_ || now - *started_ >= erase_after + plan_.draw) {
        return std::nullopt;
    }
    return Span{covered(now - *started_ - erase_after, plan_.draw), covered(now - *started_, plan_.draw)};
}

// remembers where it goes and when it set off
void BorderSlide::start(Clock::time_point now, const ScreenRect& from, const ScreenRect& to)
{
    started_ = now;
    from_ = from;
    to_ = to;
}

// moves by the easing, so the glide reads as one movement
std::optional<ScreenRect> BorderSlide::frame(Clock::time_point now) const
{
    if (!started_ || now - *started_ >= kSlideDuration + kSlideHold) {
        return std::nullopt;
    }
    const double t = covered(now - *started_, kSlideDuration);
    return blend(from_, to_, slide_easing(t));
}

// smoothstep
double slide_easing(double progress)
{
    return progress * progress * (3 - 2 * progress);
}

// the erasing starts where the staying ends, from the corners the start animation erases from
std::optional<Span> BorderSlide::erased(Clock::time_point now) const
{
    const auto erase_from = kSlideDuration + kSlideHold;
    if (!started_ || now - *started_ < erase_from || now - *started_ >= erase_from + kSlideErase) {
        return std::nullopt;
    }
    return Span{covered(now - *started_ - erase_from, kSlideErase), 1};
}

// each side moves the same fraction of its way
ScreenRect blend(const ScreenRect& from, const ScreenRect& to, double progress)
{
    const auto between = [progress](int a, int b) { return a + static_cast<int>(std::lround((b - a) * progress)); };
    return {between(from.left, to.left), between(from.top, to.top), between(from.width, to.width),
            between(from.height, to.height)};
}

// overlapping at the corners, which doesn't show
std::array<ScreenRect, 4> frame_strips(const ScreenRect& frame, int thickness)
{
    const int right = frame.left + frame.width;
    const int bottom = frame.top + frame.height;
    return {{
        {frame.left, frame.top, frame.width, thickness},
        {right - thickness, frame.top, thickness, frame.height},
        {frame.left, frame.top, thickness, frame.height},
        {frame.left, bottom - thickness, frame.width, thickness},
    }};
}

// an engine that has gone has had its exit played already
bool plays_exit_on_close(bool animation_on, bool engine_connected)
{
    return animation_on && engine_connected;
}

// the distance from the monitor's left edge becomes the distance from its right edge
ScreenRect mirrored_in(const ScreenRect& rect, const ScreenRect& monitor)
{
    return {monitor.left + monitor.width - (rect.left - monitor.left) - rect.width, rect.top, rect.width, rect.height};
}

// top is drawn leftwards and left upwards, so their fractions count from the far end
ScreenRect edge_rect(Edge edge, const Span& span, const ScreenRect& monitor, int thickness)
{
    const int right = monitor.left + monitor.width;
    const int bottom = monitor.top + monitor.height;
    switch (edge) {
    case Edge::top: {
        const int from = pixels(span.from, monitor.width);
        const int to = pixels(span.to, monitor.width);
        return {right - to, monitor.top, to - from, thickness};
    }
    case Edge::right: {
        const int from = pixels(span.from, monitor.height);
        const int to = pixels(span.to, monitor.height);
        return {right - thickness, monitor.top + from, thickness, to - from};
    }
    case Edge::left: {
        const int from = pixels(span.from, monitor.height);
        const int to = pixels(span.to, monitor.height);
        return {monitor.left, bottom - to, thickness, to - from};
    }
    case Edge::bottom:
        break;
    }
    const int from = pixels(span.from, monitor.width);
    const int to = pixels(span.to, monitor.width);
    return {monitor.left + from, bottom - thickness, to - from, thickness};
}

} // namespace sentiment::overlay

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

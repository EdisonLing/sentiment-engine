// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/border_animation.hpp"

#include <algorithm>
#include <cmath>

namespace sentiment::overlay {

namespace {

// how much of an edge a line has covered this long after it set off
double covered(Clock::duration since)
{
    const double fraction = std::chrono::duration<double>(since) / std::chrono::duration<double>(kBorderDrawDuration);
    return std::clamp(fraction, 0.0, 1.0);
}

// the pixel a fraction of a length reaches
int pixels(double fraction, int length)
{
    return static_cast<int>(std::lround(fraction * length));
}

} // namespace

// keeps the moment it set off
void BorderAnimation::start(Clock::time_point now)
{
    started_ = now;
}

// the head draws, and once the border has been whole for a while the tail erases
std::optional<Span> BorderAnimation::lit(Clock::time_point now) const
{
    constexpr auto erase_after = kBorderDrawDuration + kBorderHoldDuration;
    if (!started_ || now - *started_ >= erase_after + kBorderDrawDuration) {
        return std::nullopt;
    }
    return Span{covered(now - *started_ - erase_after), covered(now - *started_)};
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

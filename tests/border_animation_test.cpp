// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/border_animation.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::overlay::BorderAnimation;
using sentiment::overlay::Clock;
using sentiment::overlay::Edge;
using sentiment::overlay::edge_rect;
using sentiment::overlay::ScreenRect;
using sentiment::overlay::Span;

const Clock::time_point kStart{1000s};
// a monitor left of and below the primary one
const ScreenRect kMonitor{-1920, 100, 1920, 1080};

} // namespace

// guards against: erasing before the border has closed and stayed, or lines that never go away
// expected: drawing for 0.8 s, the whole border for 0.5 s, erasing for 0.8 s, then nothing
// how: look at moments before, between and after those points
TEST(BorderAnimationTest, ErasesAfterTheWholeBorderHasStayed)
{
    BorderAnimation animation;
    EXPECT_FALSE(animation.lit(kStart));
    animation.start(kStart);
    EXPECT_EQ(animation.lit(kStart), (Span{0, 0}));
    EXPECT_EQ(animation.lit(kStart + 400ms), (Span{0, 0.5}));
    EXPECT_EQ(animation.lit(kStart + 800ms), (Span{0, 1}));
    EXPECT_EQ(animation.lit(kStart + 1300ms), (Span{0, 1}));
    EXPECT_EQ(animation.lit(kStart + 1700ms), (Span{0.5, 1}));
    EXPECT_FALSE(animation.lit(kStart + 2100ms));
}

TEST(BorderAnimationTest, PlaysAgainFromTheLatestStart)
{
    BorderAnimation animation;
    animation.start(kStart);
    animation.start(kStart + 10s);
    EXPECT_EQ(animation.lit(kStart + 10s + 400ms), (Span{0, 0.5}));
}

// guards against: a line running the wrong way, e.g. from the top left, or off the monitor
// expected: top and right leave the top right corner, left and bottom the bottom left one
// how: the first quarter of each edge, then a whole edge
TEST(BorderAnimationTest, RunsEachEdgeFromItsCorner)
{
    const Span quarter{0, 0.25};
    EXPECT_EQ(edge_rect(Edge::top, quarter, kMonitor, 4), (ScreenRect{-480, 100, 480, 4}));
    EXPECT_EQ(edge_rect(Edge::right, quarter, kMonitor, 4), (ScreenRect{-4, 100, 4, 270}));
    EXPECT_EQ(edge_rect(Edge::left, quarter, kMonitor, 4), (ScreenRect{-1920, 910, 4, 270}));
    EXPECT_EQ(edge_rect(Edge::bottom, quarter, kMonitor, 4), (ScreenRect{-1920, 1176, 480, 4}));
    EXPECT_EQ(edge_rect(Edge::top, {0, 1}, kMonitor, 4), (ScreenRect{-1920, 100, 1920, 4}));
    EXPECT_EQ(edge_rect(Edge::left, {0.5, 0.5}, kMonitor, 4).height, 0);
}

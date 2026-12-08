// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/border_animation.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::overlay::BorderAnimation;
using sentiment::overlay::Clock;
using sentiment::overlay::Edge;
using sentiment::overlay::kExitBorder;
using sentiment::overlay::kStartBorder;
using sentiment::overlay::mirrored_in;
using sentiment::overlay::plays_exit_on_close;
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
    animation.start(kStart, kStartBorder);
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
    animation.start(kStart, kStartBorder);
    animation.start(kStart + 10s, kStartBorder);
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

// guards against: an exit that lasts as long as the start, or that leaves from the start's corners
// expected: half a second in all, from the top left and bottom right corners
// how: look at the end and middle of it, and at where a mirror puts the top edge's first stretch
TEST(BorderAnimationTest, ExitIsHalfASecondAndMirrored)
{
    BorderAnimation animation;
    animation.start(kStart, kExitBorder);
    EXPECT_EQ(animation.lit(kStart + 250ms), (Span{0, 1}));
    EXPECT_EQ(animation.lit(kStart + 375ms), (Span{0.5, 1}));
    EXPECT_FALSE(animation.lit(kStart + 500ms));

    const ScreenRect first_top = edge_rect(Edge::top, {0, 0.25}, kMonitor, 4);
    EXPECT_EQ(mirrored_in(first_top, kMonitor), (ScreenRect{-1920, 100, 480, 4}));
    EXPECT_EQ(mirrored_in(mirrored_in(first_top, kMonitor), kMonitor), first_top);
}

TEST(BorderAnimationTest, PlaysTheExitWhenClosedOnlyWithAnEngineAndTheAnimationOn)
{
    EXPECT_TRUE(plays_exit_on_close(true, true));
    EXPECT_FALSE(plays_exit_on_close(false, true));
    EXPECT_FALSE(plays_exit_on_close(true, false));
}

// guards against: a border that jumps instead of gliding, that never arrives, that just vanishes
// there, or that stays on the screen
// expected: it starts on the old monitor, ends whole on the new one, moves smoothly between, stays
// there for a moment, is erased from the corners of the start animation and is gone after
// how: look at the frame at the start, the middle and the end, and at the erasing after it
TEST(BorderAnimationTest, SlidesToTheOtherMonitorThenErasesIntoTheCorners)
{
    using sentiment::overlay::BorderSlide;
    using sentiment::overlay::kSlideDuration;
    using sentiment::overlay::kSlideErase;
    using sentiment::overlay::kSlideHold;
    const ScreenRect from{0, 0, 1920, 1080};
    const ScreenRect to{1920, 0, 3840, 2160};
    BorderSlide slide;
    EXPECT_FALSE(slide.frame(kStart));
    EXPECT_FALSE(slide.erased(kStart));
    slide.start(kStart, from, to);
    EXPECT_EQ(slide.frame(kStart), from);
    EXPECT_EQ(slide.destination(), to);
    EXPECT_EQ(*slide.frame(kStart + kSlideDuration / 2), (ScreenRect{960, 0, 2880, 1620}));
    // slower than constant speed at the start (which would be 192 pixels), but under way
    const ScreenRect early = *slide.frame(kStart + kSlideDuration / 10);
    EXPECT_GT(early.left, 0);
    EXPECT_LT(early.left, 192);
    EXPECT_EQ(slide.frame(kStart + kSlideDuration), to);
    EXPECT_EQ(slide.frame(kStart + kSlideDuration + kSlideHold - 1ms), to);
    EXPECT_FALSE(slide.erased(kStart + kSlideDuration + kSlideHold - 1ms));

    const auto erase_from = kStart + kSlideDuration + kSlideHold;
    EXPECT_FALSE(slide.frame(erase_from));
    EXPECT_EQ(slide.erased(erase_from), (Span{0, 1}));
    EXPECT_EQ(slide.erased(erase_from + kSlideErase / 2), (Span{0.5, 1}));
    EXPECT_FALSE(slide.erased(erase_from + kSlideErase));
}

TEST(BorderAnimationTest, MakesTheFourStripsOfAFrame)
{
    const auto strips = sentiment::overlay::frame_strips({100, 50, 1000, 600}, 4);
    EXPECT_EQ(strips[static_cast<std::size_t>(Edge::top)], (ScreenRect{100, 50, 1000, 4}));
    EXPECT_EQ(strips[static_cast<std::size_t>(Edge::right)], (ScreenRect{1096, 50, 4, 600}));
    EXPECT_EQ(strips[static_cast<std::size_t>(Edge::left)], (ScreenRect{100, 50, 4, 600}));
    EXPECT_EQ(strips[static_cast<std::size_t>(Edge::bottom)], (ScreenRect{100, 646, 1000, 4}));
}

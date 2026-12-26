// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/target_view.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::obs::TargetView;
using sentiment::obs::View;
using sentiment::obs::WindowSighting;

constexpr WindowSighting kClosed{};
constexpr WindowSighting kSeen{.open = true, .has_picture = true};
constexpr WindowSighting kNoPicture{.open = true};
constexpr WindowSighting kMinimized{.open = true, .minimized = true};
constexpr WindowSighting kFullScreen{.open = true, .takes_over_screen = true};

const TargetView::Clock::time_point kStart{};

} // namespace

// a clip has no gap at the switch: the monitor goes only once the window can take its place
TEST(TargetViewTest, ShowsTheMonitorUntilTheWindowHasAPicture)
{
    TargetView view;
    EXPECT_EQ(view.look(kNoPicture, kStart), View::window_over_monitor);
    EXPECT_EQ(view.look(kNoPicture, kStart + 1s), View::window_over_monitor);
    EXPECT_EQ(view.look(kSeen, kStart + 1100ms), View::window);
}

// guards against: the desktop behind a game ending up in a clip whenever the game's picture is gone
// for a moment
// expected: a minimized window never brings the monitor back, however long, also when it is
// minimized from the start; a game between two windows doesn't within the patience
// how: go through each at times around the limit
TEST(TargetViewTest, KeepsTheDesktopOutOnceTheWindowWasSeen)
{
    TargetView view;
    EXPECT_EQ(view.look(kMinimized, kStart), View::window);
    EXPECT_EQ(view.look(kMinimized, kStart + 1h), View::window);
    EXPECT_EQ(view.look(kSeen, kStart + 1h), View::window);
    EXPECT_EQ(view.look(kClosed, kStart + 1h), View::window);
    EXPECT_EQ(view.look(kNoPicture, kStart + 1h + 1900ms), View::window);
    EXPECT_EQ(view.look(kSeen, kStart + 1h + 1950ms), View::window);
    // the time starts over
    EXPECT_EQ(view.look(kClosed, kStart + 2h), View::window);
    EXPECT_EQ(view.look(kClosed, kStart + 2h + 1900ms), View::window);
}

// guards against: black clips of a window that can't be captured any more
// expected: the monitor stands in after the patience, until the window has a picture again
// how: lose the picture and look before and after the limit
TEST(TargetViewTest, FallsBackToTheMonitorWhenThePictureStaysAway)
{
    TargetView view;
    view.look(kSeen, kStart);
    EXPECT_EQ(view.look(kNoPicture, kStart + 1s), View::window);
    EXPECT_EQ(view.look(kNoPicture, kStart + 1s + TargetView::kPatience), View::window_over_monitor);
    EXPECT_EQ(view.look(kNoPicture, kStart + 1min), View::window_over_monitor);
    EXPECT_EQ(view.look(kSeen, kStart + 1min), View::window);
}

// a program that leaves the full screen is minimized or has a window again, and neither shows the
// desktop
TEST(TargetViewTest, ShowsTheMonitorOfAProgramInExclusiveFullScreen)
{
    TargetView view;
    EXPECT_EQ(view.look(kFullScreen, kStart), View::windows_monitor);
    EXPECT_EQ(view.look(kNoPicture, kStart + 1s), View::window);
    EXPECT_EQ(view.look(kMinimized, kStart + 2s), View::window);
    WindowSighting minimized_first = kFullScreen;
    minimized_first.minimized = true;
    EXPECT_EQ(view.look(minimized_first, kStart + 3s), View::window);
}

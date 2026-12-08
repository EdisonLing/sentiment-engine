// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/border_window.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <chrono>

using sentiment::overlay::BorderWindow;
using sentiment::overlay::Edge;

// guards against: windows that stay on the screen, a frame timer that keeps running (a cost for
// nothing), lines that end up in clips, or that swallow clicks
// expected: four click-through windows left out of captures; after the play they are hidden and
// the thread gets no more timer messages
// how: play on a part of the screen and pump messages until it ends, then watch a quiet moment
TEST(BorderWindowLiveTest, PlaysOnceThenLeavesNothingRunning)
{
    BorderWindow border;
    EXPECT_EQ(border.native_handle(Edge::top), nullptr);
    border.play({0, 0, 640, 480}, 1, sentiment::overlay::kStartBorder);
    ASSERT_TRUE(border.playing());
    for (const Edge edge : {Edge::top, Edge::right, Edge::left, Edge::bottom}) {
        const HWND window = static_cast<HWND>(border.native_handle(edge));
        ASSERT_NE(window, nullptr);
        const LONG_PTR style = ::GetWindowLongPtrW(window, GWL_EXSTYLE);
        EXPECT_TRUE(style & WS_EX_TRANSPARENT);
        EXPECT_TRUE(style & WS_EX_NOACTIVATE);
        DWORD affinity = 0;
        ASSERT_TRUE(::GetWindowDisplayAffinity(window, &affinity));
        EXPECT_EQ(affinity, static_cast<DWORD>(WDA_EXCLUDEFROMCAPTURE));
    }

    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    MSG message;
    while (border.playing() && std::chrono::steady_clock::now() < give_up) {
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            ::DispatchMessageW(&message);
        }
    }
    ASSERT_FALSE(border.playing());
    for (const Edge edge : {Edge::top, Edge::right, Edge::left, Edge::bottom}) {
        EXPECT_FALSE(::IsWindowVisible(static_cast<HWND>(border.native_handle(edge))));
    }
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        ::DispatchMessageW(&message);
    }
    ::Sleep(100);
    EXPECT_FALSE(::PeekMessageW(&message, nullptr, WM_TIMER, WM_TIMER, PM_REMOVE));
}

// guards against: the exit animation leaving a window or a timer behind
// expected: it plays on the same windows, mirrored, and ends within a second
// how: play it after the start one and pump messages until it ends
TEST(BorderWindowLiveTest, PlaysTheExitAfterTheStart)
{
    BorderWindow border;
    border.play({0, 0, 640, 480}, 1, sentiment::overlay::kStartBorder);
    border.play({0, 0, 640, 480}, 1, sentiment::overlay::kExitBorder);
    ASSERT_TRUE(border.playing());
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    MSG message;
    while (border.playing() && std::chrono::steady_clock::now() < give_up) {
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            ::DispatchMessageW(&message);
        }
    }
    EXPECT_FALSE(border.playing());
    EXPECT_FALSE(::IsWindowVisible(static_cast<HWND>(border.native_handle(Edge::left))));
}

// guards against: the border lines staying hidden from captures when the overlay is to be seen in them
// expected: windows made capturable have no display affinity
// how: play one capturable and read an edge's affinity back
TEST(BorderWindowLiveTest, CanBeShownInCaptures)
{
    BorderWindow border{true};
    border.play({0, 0, 640, 480}, 1, sentiment::overlay::kStartBorder);
    DWORD affinity = 1;
    ASSERT_TRUE(::GetWindowDisplayAffinity(static_cast<HWND>(border.native_handle(Edge::top)), &affinity));
    EXPECT_EQ(affinity, static_cast<DWORD>(WDA_NONE));
}

// guards against: a slide that leaves windows or a timer behind, or that starts on nothing
// expected: four windows glide between two monitors' rectangles and are hidden when it is done
// how: slide, pump messages until it ends and look at the windows
TEST(BorderWindowLiveTest, SlidesBetweenMonitorsThenLeavesNothingRunning)
{
    BorderWindow border;
    border.slide({0, 0, 640, 480}, {700, 0, 800, 600}, 1);
    ASSERT_TRUE(border.playing());
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    MSG message;
    while (border.playing() && std::chrono::steady_clock::now() < give_up) {
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            ::DispatchMessageW(&message);
        }
    }
    EXPECT_FALSE(border.playing());
    for (const Edge edge : {Edge::top, Edge::right, Edge::left, Edge::bottom}) {
        EXPECT_FALSE(::IsWindowVisible(static_cast<HWND>(border.native_handle(edge))));
    }
}

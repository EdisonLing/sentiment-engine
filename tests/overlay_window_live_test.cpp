// SPDX-License-Identifier: GPL-2.0-or-later

#include "interactive_desktop.hpp"
#include "overlay/overlay_window.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <stdexcept>

namespace {

using sentiment::overlay::Badge;
using sentiment::overlay::Dot;
using sentiment::overlay::GdiplusSession;
using sentiment::overlay::OverlayOptions;
using sentiment::overlay::OverlayWindow;

// handles waiting window messages, so changes to the window take effect
void pump_messages()
{
    MSG message;
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        ::DispatchMessageW(&message);
    }
}

class OverlayWindowLiveTest : public ::testing::Test {
protected:
    GdiplusSession gdiplus_;
};

} // namespace

// guards against: an indicator that gets in the way (takes clicks or the focus, shows in Alt+Tab)
// or ends up in the user's own clips
// expected: the window is on top, passes input through, never activates, stays out of Alt+Tab and
// is excluded from capture
// how: create the window and read its styles and display affinity back from Windows
TEST_F(OverlayWindowLiveTest, IsClickThroughTopmostAndLeftOutOfCaptures)
{
    OverlayWindow overlay{OverlayOptions{}};
    const HWND window = static_cast<HWND>(overlay.native_handle());
    const LONG_PTR styles = ::GetWindowLongPtrW(window, GWL_EXSTYLE);
    const LONG_PTR required[] = {WS_EX_LAYERED, WS_EX_TRANSPARENT, WS_EX_TOPMOST, WS_EX_NOACTIVATE, WS_EX_TOOLWINDOW};
    for (const LONG_PTR wanted : required) {
        EXPECT_TRUE(styles & wanted) << "missing style " << wanted;
    }
    DWORD affinity = 0;
    ASSERT_TRUE(::GetWindowDisplayAffinity(window, &affinity));
    EXPECT_EQ(affinity, static_cast<DWORD>(WDA_EXCLUDEFROMCAPTURE));
}

// guards against: --capturable being ignored, or the overlay staying hidden from captures when asked to show
// expected: with the option the window has no display affinity, so captures see it
// how: create the window with the option and read the affinity back
TEST_F(OverlayWindowLiveTest, CanBeShownInCaptures)
{
    OverlayOptions options;
    options.capturable = true;
    OverlayWindow overlay{options};
    DWORD affinity = 1;
    ASSERT_TRUE(::GetWindowDisplayAffinity(static_cast<HWND>(overlay.native_handle()), &affinity));
    EXPECT_EQ(affinity, static_cast<DWORD>(WDA_NONE));
}

// guards against: the indicator showing when there is nothing to show, or eating the mouse where it
// is drawn
// expected: hidden until a badge has content, hidden again when it has none; while shown, the window
// under the point in its middle is not the overlay, and showing it doesn't change the focus
// how: show badges and ask Windows what is visible and what is under the point
TEST_F(OverlayWindowLiveTest, ShowsOnlyContentAndNeverCatchesTheMouseOrFocus)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    OverlayWindow overlay{OverlayOptions{}};
    const HWND window = static_cast<HWND>(overlay.native_handle());
    EXPECT_FALSE(::IsWindowVisible(window));

    const HWND focused = ::GetForegroundWindow();
    overlay.show(Badge{Dot::recording, {}});
    pump_messages();
    EXPECT_TRUE(::IsWindowVisible(window));
    EXPECT_EQ(::GetForegroundWindow(), focused);

    RECT area{};
    ASSERT_TRUE(::GetWindowRect(window, &area));
    EXPECT_GT(area.right - area.left, 10);
    const POINT middle{(area.left + area.right) / 2, (area.top + area.bottom) / 2};
    EXPECT_NE(::WindowFromPoint(middle), window);

    overlay.show(Badge{});
    pump_messages();
    EXPECT_FALSE(::IsWindowVisible(window));
}

TEST_F(OverlayWindowLiveTest, RefusesAMonitorThatDoesNotExist)
{
    OverlayOptions options;
    options.monitor = 63;
    options.primary_monitor = false;
    EXPECT_THROW(OverlayWindow window{options}, std::runtime_error);
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/overlay_window.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <vector>

namespace {

using sentiment::overlay::overlay_area;
using sentiment::overlay::OverlayOptions;
using sentiment::overlay::ScreenRect;
using sentiment::platform::MonitorInfo;

// two monitors side by side, the second one primary
const std::vector<MonitorInfo> kMonitors{
    {.id = "left", .work_area = {-1920, 0, 1920, 1040}},
    {.id = "main", .work_area = {0, 0, 3840, 2100}, .primary = true},
};
const ScreenRect kLeft{-1920, 0, 1920, 1040};
const ScreenRect kMain{0, 0, 3840, 2100};

} // namespace

// guards against: the indicator on another screen than the recorded one, or nowhere after that
// screen is unplugged
// expected: the captured monitor, and the primary one when it is unknown or gone
// how: ask for each case with the captured monitor not being the primary one
TEST(OverlayAreaTest, SitsOnTheCapturedMonitorOrElseThePrimaryOne)
{
    EXPECT_EQ(overlay_area(kMonitors, OverlayOptions{}, "left"), kLeft);
    EXPECT_EQ(overlay_area(kMonitors, OverlayOptions{}, "main"), kMain);
    EXPECT_EQ(overlay_area(kMonitors, OverlayOptions{}, "unplugged"), kMain);
    EXPECT_EQ(overlay_area(kMonitors, OverlayOptions{}, ""), kMain);
    EXPECT_THROW(overlay_area({}, OverlayOptions{}, "left"), std::runtime_error);
}

TEST(OverlayAreaTest, StaysOnTheMonitorTheUserNamed)
{
    OverlayOptions options;
    options.primary_monitor = false;
    options.monitor = 0;
    EXPECT_EQ(overlay_area(kMonitors, options, "main"), kLeft);
    options.monitor = 5;
    EXPECT_THROW(overlay_area(kMonitors, options, "main"), std::runtime_error);
}

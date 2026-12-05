// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/monitors.hpp"

#include <gtest/gtest.h>

#include <set>
#include <string>

// holds on any desktop; a session with no monitor at all has nothing to check
TEST(MonitorsTest, ListsEachMonitorOnceWithOnePrimary)
{
    const auto monitors = sentiment::platform::list_monitors();
    if (monitors.empty()) {
        GTEST_SKIP() << "no monitor on this machine";
    }
    std::set<std::string> ids;
    int primaries = 0;
    for (const auto& monitor : monitors) {
        EXPECT_FALSE(monitor.id.empty());
        EXPECT_TRUE(ids.insert(monitor.id).second) << monitor.id;
        EXPECT_GT(monitor.bounds.width, 0);
        EXPECT_GT(monitor.bounds.height, 0);
        EXPECT_LE(monitor.work_area.height, monitor.bounds.height);
        primaries += monitor.primary ? 1 : 0;
    }
    EXPECT_EQ(primaries, 1);
}

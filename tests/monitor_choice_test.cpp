// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/monitor_choice.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using sentiment::obs::choose_monitor;

const std::vector<std::string> kIds{"left", "middle", "right"};

} // namespace

TEST(MonitorChoiceTest, CountsTheIndexWhenNoMonitorIsNamed)
{
    EXPECT_EQ(choose_monitor(kIds, "", 2), 2u);
    EXPECT_EQ(choose_monitor(kIds, "", 3), std::nullopt);
    EXPECT_EQ(choose_monitor({}, "", 0), std::nullopt);
}

// guards against: recording a screen the user didn't pick, e.g. after their monitor is unplugged
// expected: a named monitor wins over the index, and a missing one gives nothing
// how: name a monitor with an index that points elsewhere, then one that isn't in the list
TEST(MonitorChoiceTest, TakesTheNamedMonitorOrNone)
{
    EXPECT_EQ(choose_monitor(kIds, "right", 0), 2u);
    EXPECT_EQ(choose_monitor(kIds, "unplugged", 0), std::nullopt);
}

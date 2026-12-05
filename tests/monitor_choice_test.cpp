// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/monitor_choice.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using sentiment::obs::choose_monitor;
using sentiment::obs::MonitorChoice;

const std::vector<std::string> kIds{"left", "middle", "right"};

} // namespace

TEST(MonitorChoiceTest, CountsTheIndexWhenNoMonitorIsNamed)
{
    EXPECT_EQ(choose_monitor(kIds, "", 2, "middle"), (MonitorChoice{2, false}));
    EXPECT_EQ(choose_monitor(kIds, "", 3, "middle"), std::nullopt);
    EXPECT_EQ(choose_monitor({}, "", 0, ""), std::nullopt);
}

// guards against: an unplugged monitor stopping the engine from starting, or the index quietly
// picking another screen without saying so
// expected: a named monitor wins over the index; a missing one gives the primary, marked as
// standing in
// how: name a monitor with an index that points elsewhere, then one that isn't in the list
TEST(MonitorChoiceTest, TakesTheNamedMonitorOrElseThePrimaryOne)
{
    EXPECT_EQ(choose_monitor(kIds, "right", 0, "middle"), (MonitorChoice{2, false}));
    EXPECT_EQ(choose_monitor(kIds, "unplugged", 0, "middle"), (MonitorChoice{1, true}));
    EXPECT_EQ(choose_monitor(kIds, "unplugged", 2, ""), (MonitorChoice{0, true}));
    EXPECT_EQ(choose_monitor({}, "unplugged", 0, ""), std::nullopt);
}

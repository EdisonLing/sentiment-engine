// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/monitor_size.hpp"

#include "obs/capture_sources.hpp"
#include "platform/monitors.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

using sentiment::core::fit_picture_size;
using sentiment::core::PictureSize;
using sentiment::obs::CaptureSettings;
using sentiment::obs::chosen_monitor_picture_size;
using sentiment::obs::monitor_picture_size;
using sentiment::platform::list_monitors;
using sentiment::platform::MonitorInfo;

// the size to record this monitor at
PictureSize expected_size(const MonitorInfo& monitor)
{
    return fit_picture_size(
        {static_cast<std::uint32_t>(monitor.bounds.width), static_cast<std::uint32_t>(monitor.bounds.height)});
}

} // namespace

TEST(MonitorSizeTest, KnowsTheSizeOfEveryMonitorAndOfNoOther)
{
    for (const MonitorInfo& monitor : list_monitors()) {
        EXPECT_EQ(monitor_picture_size(monitor.id), expected_size(monitor)) << monitor.id;
    }
    EXPECT_EQ(monitor_picture_size("no such monitor"), std::nullopt);
    EXPECT_EQ(monitor_picture_size(""), std::nullopt);
}

// guards against: the engine starting in the size of another monitor than the one it captures
// expected: the monitor named, the one at the index, or the primary one standing in for one that is gone
// how: choose each of this PC's monitors in every way. without a monitor there is nothing to choose
TEST(MonitorSizeTest, TakesTheMonitorTheSettingsChoose)
{
    const std::vector<MonitorInfo> monitors = list_monitors();
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        CaptureSettings by_id;
        by_id.monitor_id = monitors[i].id;
        EXPECT_EQ(chosen_monitor_picture_size(by_id), expected_size(monitors[i]));
        CaptureSettings by_index;
        by_index.monitor_index = i;
        EXPECT_EQ(chosen_monitor_picture_size(by_index), expected_size(monitors[i]));
        if (monitors[i].primary) {
            CaptureSettings unplugged;
            unplugged.monitor_id = "unplugged";
            EXPECT_EQ(chosen_monitor_picture_size(unplugged), expected_size(monitors[i]));
        }
    }
    CaptureSettings past_the_end;
    past_the_end.monitor_index = monitors.size();
    EXPECT_EQ(chosen_monitor_picture_size(past_the_end), std::nullopt);
}

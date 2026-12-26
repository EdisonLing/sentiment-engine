// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/size_change_watch.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::app::SizeChangeWatch;
using sentiment::core::PictureSize;

constexpr PictureSize kInUse{3840, 2160};
constexpr PictureSize kOther{1920, 1080};
constexpr PictureSize kThird{2560, 1440};
constexpr SizeChangeWatch::Clock::time_point kStart{};

} // namespace

TEST(SizeChangeWatchTest, WaitsUntilTheSizeHasStayed)
{
    SizeChangeWatch watch{5s};
    EXPECT_FALSE(watch.look(kInUse, kInUse, kStart));
    EXPECT_FALSE(watch.look(kOther, kInUse, kStart + 10s));
    EXPECT_FALSE(watch.look(kOther, kInUse, kStart + 14999ms));
    EXPECT_TRUE(watch.look(kOther, kInUse, kStart + 15s));
}

// guards against: footage dropped each time a game in exclusive full screen loses the focus for a moment
// expected: a size that goes back in time never counts, however often that happens
// how: change the size for 4 of the 5 seconds, again and again
TEST(SizeChangeWatchTest, ForgetsASizeThatGoesBack)
{
    SizeChangeWatch watch{5s};
    for (int i = 0; i < 5; ++i) {
        const auto start = kStart + i * 8s;
        EXPECT_FALSE(watch.look(kOther, kInUse, start));
        EXPECT_FALSE(watch.look(kOther, kInUse, start + 4s));
        EXPECT_FALSE(watch.look(kInUse, kInUse, start + 5s));
    }
}

TEST(SizeChangeWatchTest, CountsEachSizeFromItsOwnStart)
{
    SizeChangeWatch watch{5s};
    EXPECT_FALSE(watch.look(kOther, kInUse, kStart));
    EXPECT_FALSE(watch.look(kThird, kInUse, kStart + 4s));
    EXPECT_FALSE(watch.look(kThird, kInUse, kStart + 8s));
    EXPECT_TRUE(watch.look(kThird, kInUse, kStart + 9s));
}

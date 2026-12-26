// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_load.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace {

using sentiment::obs::EncoderLoad;
using sentiment::obs::FrameCounts;

// feeds a load with checks of 240 frames each
class EncoderLoadTest : public ::testing::Test {
protected:
    // makes this many checks that skip as many frames each; returns how often behind() changed
    int check(int times, std::uint32_t skipped)
    {
        int changes = 0;
        for (int i = 0; i < times; ++i) {
            counts_.total += 240;
            counts_.skipped += skipped;
            changes += load_.update(counts_) ? 1 : 0;
        }
        return changes;
    }

    FrameCounts counts_;
    EncoderLoad load_;
};

TEST_F(EncoderLoadTest, KeepsUpAtFirst)
{
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
}

// guards against: a warning for a game that loads, one that comes again and again during the same
// overload, or none at all
// expected: behind after exactly ten checks in a row with skipped frames, told once
// how: nine such checks, a good one, then ten and many more
TEST_F(EncoderLoadTest, FallsBehindOnceAfterARowOfSkippingChecks)
{
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 1, 60), 0);
    EXPECT_TRUE(load_.struggling());
    EXPECT_EQ(check(1, 0), 0);
    EXPECT_FALSE(load_.struggling());

    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 1, 60), 0);
    EXPECT_FALSE(load_.behind());
    EXPECT_EQ(check(1, 60), 1);
    EXPECT_TRUE(load_.behind());
    EXPECT_EQ(check(100, 60), 0);
    EXPECT_TRUE(load_.behind());
}

TEST_F(EncoderLoadTest, KeepsUpAgainAfterARowOfGoodChecks)
{
    ASSERT_EQ(check(EncoderLoad::kChecksToTell, 60), 1);
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 1, 0), 0);
    EXPECT_EQ(check(1, 60), 0);
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 1, 0), 0);
    EXPECT_TRUE(load_.behind());
    EXPECT_TRUE(load_.struggling());
    EXPECT_EQ(check(1, 0), 1);
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
}

TEST_F(EncoderLoadTest, AFewSkippedFramesDontCount)
{
    EXPECT_EQ(check(100, 4), 0);
    EXPECT_FALSE(load_.struggling());
    EXPECT_EQ(check(EncoderLoad::kChecksToTell, 5), 1);
}

TEST_F(EncoderLoadTest, ChecksWithoutFramesArentSkipping)
{
    for (int i = 0; i < 100; ++i) {
        EXPECT_FALSE(load_.update({}));
    }
    EXPECT_FALSE(load_.behind());
}

// a new size or frame rate resets libobs's counts, and what was seen of the old one says nothing
TEST_F(EncoderLoadTest, CountsThatWentBackStartOver)
{
    ASSERT_EQ(check(EncoderLoad::kChecksToTell, 60), 1);
    counts_ = {120, 0};
    EXPECT_TRUE(load_.update(counts_));
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
    EXPECT_FALSE(load_.update(counts_));
}

TEST_F(EncoderLoadTest, RestartIgnoresWhatWasSkippedBefore)
{
    load_.restart({1000, 900});
    EXPECT_FALSE(load_.update({1240, 900}));
    EXPECT_FALSE(load_.struggling());
}

} // namespace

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
    // makes this many checks that skip as many frames each, with as many drawn late; returns how often
    // behind() changed
    int check(int times, std::uint32_t skipped, std::uint32_t late = 0)
    {
        int changes = 0;
        for (int i = 0; i < times; ++i) {
            counts_.total += 240;
            counts_.skipped += skipped;
            counts_.late += late;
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

// guards against: blaming the encoder when other programs keep the processor busy. libobs then draws
// frames late and counts most of them as skipped, although the encoder has time to spare
// expected: never behind, however long it lasts, and a save that fails isn't put down to the encoder
// how: many checks with about as many late frames as skipped ones, or with more
TEST_F(EncoderLoadTest, FramesDrawnLateArentTheEncodersFault)
{
    EXPECT_EQ(check(100, 60, 60), 0);
    EXPECT_FALSE(load_.struggling());
    EXPECT_EQ(check(100, 60, 80), 0);
    EXPECT_FALSE(load_.struggling());
    EXPECT_EQ(check(100, 64, 60), 0);
    EXPECT_FALSE(load_.behind());
}

// a frame can be counted as late at one check and as skipped at the next
TEST_F(EncoderLoadTest, LateFramesSkippedAtTheNextCheckArentFallingBehind)
{
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(check(1, 0, 10), 0);
        EXPECT_EQ(check(1, 10, 0), 0);
    }
    EXPECT_FALSE(load_.behind());
}

// guards against: late frames hiding an encoder that really is too slow
TEST_F(EncoderLoadTest, FallsBehindWhileFramesAreDrawnLateToo)
{
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 1, 65, 60), 0);
    EXPECT_EQ(check(1, 65, 60), 1);
    EXPECT_TRUE(load_.behind());
    // only the late ones are left
    EXPECT_EQ(check(EncoderLoad::kChecksToTell, 60, 60), 1);
    EXPECT_FALSE(load_.behind());
}

TEST_F(EncoderLoadTest, ChecksWithoutFramesArentSkipping)
{
    for (int i = 0; i < 100; ++i) {
        EXPECT_FALSE(load_.update({}));
    }
    EXPECT_FALSE(load_.behind());
}

// a new size or frame rate resets libobs's counts but the late frames', and what was seen of the old
// one says nothing
TEST_F(EncoderLoadTest, CountsThatWentBackStartOver)
{
    ASSERT_EQ(check(EncoderLoad::kChecksToTell, 60), 1);
    counts_ = {120, 0, 500};
    EXPECT_TRUE(load_.update(counts_));
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
    EXPECT_FALSE(load_.update(counts_));
}

TEST_F(EncoderLoadTest, RestartIgnoresWhatWasSkippedBefore)
{
    load_.restart({1000, 900, 50});
    EXPECT_FALSE(load_.update({1240, 900, 50}));
    EXPECT_FALSE(load_.struggling());
}

} // namespace

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_load.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace {

using sentiment::obs::EncoderLoad;
using sentiment::obs::FrameCounts;
using sentiment::obs::describe;
using sentiment::obs::is_notable;

// feeds a load with checks a second apart, at 240 frames a second
class EncoderLoadTest : public ::testing::Test {
protected:
    // makes this many checks that encode as many frames each; returns how often behind() changed
    int check(int times, std::uint32_t encoded)
    {
        int changes = 0;
        for (int i = 0; i < times; ++i) {
            counts_.due += 240;
            counts_.encoded += encoded;
            changes += load_.update(counts_) ? 1 : 0;
        }
        return changes;
    }

    FrameCounts counts_{.frame_rate = 240};
    EncoderLoad load_;
};

TEST_F(EncoderLoadTest, KeepsUpAtFirst)
{
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
}

// guards against: a warning for a game that loads, one that comes again and again during the same
// overload, or none at all
// expected: behind after exactly ten checks in a row that are two seconds behind, told once
// how: get there, make nine such checks, catch up, then ten and many more
TEST_F(EncoderLoadTest, FallsBehindOnceAfterARowOfChecksTooFarBehind)
{
    EXPECT_EQ(check(1, 0), 0);
    EXPECT_FALSE(load_.struggling());
    EXPECT_EQ(check(1, 0), 0);
    EXPECT_TRUE(load_.struggling());
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 2, 240), 0);
    EXPECT_EQ(check(1, 241), 0);
    EXPECT_FALSE(load_.struggling());

    EXPECT_EQ(check(1, 239), 0);
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 2, 240), 0);
    EXPECT_FALSE(load_.behind());
    EXPECT_EQ(check(1, 240), 1);
    EXPECT_TRUE(load_.behind());
    EXPECT_EQ(check(100, 180), 0);
    EXPECT_TRUE(load_.behind());
}

TEST_F(EncoderLoadTest, KeepsUpAgainAfterARowOfGoodChecks)
{
    ASSERT_EQ(check(EncoderLoad::kChecksToTell + 1, 0), 1);
    counts_.encoded = counts_.due;
    EXPECT_EQ(check(EncoderLoad::kChecksToTell - 1, 240), 0);
    EXPECT_TRUE(load_.behind());
    EXPECT_TRUE(load_.struggling());
    EXPECT_EQ(check(1, 240), 1);
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
}

// guards against: a real overload that isn't told, or only when clips fail already. an encoder that
// manages 187 of 240 frames a second can't finish a save within 10 seconds after about 45
// expected: told within 20 seconds
TEST_F(EncoderLoadTest, TellsAnOverloadLongBeforeSavesFail)
{
    EXPECT_EQ(check(20, 187), 1);
    EXPECT_TRUE(load_.behind());
    EXPECT_LT(load_.last_check().seconds_behind, 5);
}

// guards against: blaming the encoder when other programs keep the processor busy. libobs then draws
// frames late and has others encoded in their place, although the encoder has time to spare
// expected: never behind, however many are late and repeated, and whichever of the two are more
// how: many checks where all frames get encoded, a few of them only by the next check
TEST_F(EncoderLoadTest, LateAndRepeatedFramesArentFallingBehind)
{
    for (int i = 0; i < 200; ++i) {
        counts_.late += 60;
        counts_.repeated += i < 100 ? 110 : 40;
        EXPECT_EQ(check(1, i % 2 == 0 ? 200 : 280), 0);
        EXPECT_FALSE(load_.struggling());
    }
}

// guards against: late frames hiding an encoder that really is too slow
TEST_F(EncoderLoadTest, FallsBehindWhileFramesAreDrawnLateToo)
{
    int changes = 0;
    for (int i = 0; i < 20; ++i) {
        counts_.late += 100;
        counts_.repeated += 100;
        changes += check(1, 187);
    }
    EXPECT_EQ(changes, 1);
    EXPECT_TRUE(load_.behind());
}

// guards against: frames that were left when the counting began making up for later ones, so that an
// overload is told too late
// how: encode more than is due for a while, then fall behind
TEST_F(EncoderLoadTest, CatchingUpAtFirstDoesntCountLater)
{
    EXPECT_EQ(check(10, 480), 0);
    EXPECT_EQ(check(2, 0), 0);
    EXPECT_TRUE(load_.struggling());
}

TEST_F(EncoderLoadTest, ChecksWithoutFramesArentFallingBehind)
{
    for (int i = 0; i < 100; ++i) {
        EXPECT_FALSE(load_.update({}));
    }
    EXPECT_FALSE(load_.behind());
}

// a new size or frame rate resets some of libobs's counts, and what was seen of the old one says nothing
TEST_F(EncoderLoadTest, CountsThatWentBackStartOver)
{
    ASSERT_EQ(check(EncoderLoad::kChecksToTell + 1, 0), 1);
    counts_.encoded = 120;
    ASSERT_FALSE(load_.update(counts_));
    counts_.encoded = 60;
    EXPECT_TRUE(load_.update(counts_));
    EXPECT_FALSE(load_.behind());
    EXPECT_FALSE(load_.struggling());
    EXPECT_FALSE(load_.update(counts_));
}

TEST_F(EncoderLoadTest, RestartIgnoresWhatWasMissedBefore)
{
    load_.restart({.due = 9000, .encoded = 100, .repeated = 900, .late = 50, .frame_rate = 240});
    EXPECT_FALSE(load_.update({.due = 9240, .encoded = 340, .repeated = 900, .late = 50, .frame_rate = 240}));
    EXPECT_FALSE(load_.struggling());
    EXPECT_EQ(load_.last_check().seconds_behind, 0);
}

TEST_F(EncoderLoadTest, DescribesAChecksOwnFramesForTheLog)
{
    ASSERT_EQ(check(1, 240), 0);
    EXPECT_FALSE(is_notable(load_.last_check()));
    counts_.repeated += 4;
    ASSERT_EQ(check(1, 240), 0);
    EXPECT_FALSE(is_notable(load_.last_check()));
    counts_.repeated += 5;
    counts_.late += 3;
    ASSERT_EQ(check(1, 180), 0);
    EXPECT_TRUE(is_notable(load_.last_check()));
    EXPECT_EQ(describe(load_.last_check()),
              "encoder check: 240 frames due, 180 encoded, 5 repeated, 3 drawn late, 0.25 s behind");
    ASSERT_EQ(check(1, 240), 0);
    EXPECT_TRUE(is_notable(load_.last_check()));
}

} // namespace

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_load.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace {

using sentiment::core::EncoderBehindCause;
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
    EXPECT_EQ(load_.behind(), EncoderBehindCause::settings_too_high);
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

// guards against: blaming the settings when other programs have the PC. these are the counts of a run at
// 1920x1080 and 120 fps with 32 threads that did nothing but keep the processor busy, one check a
// second. drawing stood still for seconds at a time, and the encoder caught up as soon as it could
// expected: behind once, because of the busy PC, and once over it. never the settings
TEST_F(EncoderLoadTest, ABusyProcessorIsntTooHighSettings)
{
    const EncoderLoad::Check checks[] = {
        {60, 9, 0, 44}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
        {0, 0, 0, 0}, {0, 0, 0, 0}, {897, 37, 35, 862}, {0, 124, 118, 0},
        {0, 112, 112, 0}, {0, 80, 80, 0}, {0, 96, 96, 0}, {0, 64, 64, 0},
        {0, 96, 96, 0}, {839, 64, 64, 804}, {0, 64, 64, 0}, {0, 32, 32, 0},
        {0, 32, 32, 0}, {0, 64, 64, 0}, {614, 80, 77, 581}, {0, 76, 75, 0},
        {0, 68, 68, 0}, {0, 64, 64, 0}, {481, 64, 64, 461}, {12, 61, 61, 0},
        {0, 64, 64, 0}, {270, 64, 64, 238}, {168, 82, 82, 133}, {0, 46, 46, 0},
        {270, 51, 51, 232}, {120, 311, 306, 0}, {120, 315, 315, 0}, {120, 315, 312, 0},
        {121, 315, 314, 0}, {120, 316, 316, 0}, {120, 316, 316, 0}, {120, 315, 310, 0},
        {120, 315, 311, 0}, {120, 316, 311, 0}, {120, 315, 302, 0}, {120, 189, 86, 0},
    };
    counts_.frame_rate = 120;
    std::vector<std::optional<EncoderBehindCause>> changes;
    const auto feed = [&](const EncoderLoad::Check& check) {
        counts_.due += check.due;
        counts_.encoded += check.encoded;
        counts_.repeated += check.repeated;
        counts_.late += check.late;
        if (load_.update(counts_)) {
            changes.push_back(load_.behind());
        }
        EXPECT_NE(load_.struggling(), EncoderBehindCause::settings_too_high);
    };
    for (const EncoderLoad::Check& check : checks) {
        feed(check);
    }
    for (int i = 0; i < 30; ++i) {
        feed({.due = 120, .encoded = 120});
    }
    EXPECT_EQ(changes, (std::vector<std::optional<EncoderBehindCause>>{EncoderBehindCause::pc_busy, std::nullopt}));
}

// guards against: a busy PC hiding settings that are too high, for as long as the encoder is behind
// expected: the busy PC first, then the settings once frames are on time and it still falls behind. more
// late frames after that change nothing
TEST_F(EncoderLoadTest, TooHighSettingsAreToldOnceThePcIsntBusy)
{
    const auto late_checks = [&] {
        int changes = 0;
        for (int i = 0; i < 20; ++i) {
            counts_.late += 100;
            counts_.repeated += 100;
            changes += check(1, 187);
        }
        return changes;
    };
    EXPECT_EQ(late_checks(), 1);
    EXPECT_EQ(load_.behind(), EncoderBehindCause::pc_busy);
    EXPECT_EQ(check(20, 187), 1);
    EXPECT_EQ(load_.behind(), EncoderBehindCause::settings_too_high);
    EXPECT_EQ(late_checks(), 0);
    EXPECT_EQ(load_.behind(), EncoderBehindCause::settings_too_high);
}

// a few late frames happen on any PC
TEST_F(EncoderLoadTest, AFewLateFramesArentABusyPc)
{
    for (int i = 0; i < 20; ++i) {
        counts_.late += 20;
        check(1, 187);
    }
    EXPECT_EQ(load_.behind(), EncoderBehindCause::settings_too_high);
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

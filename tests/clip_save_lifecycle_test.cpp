// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/clip_save_lifecycle.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::core::SaveFailure;
using sentiment::obs::ClipSaveLifecycle;
using sentiment::obs::Clock;

constexpr Clock::time_point kStart{};

TEST(ClipSaveLifecycle, StartsIdle)
{
    const ClipSaveLifecycle save;
    EXPECT_FALSE(save.saving());
    EXPECT_FALSE(save.deadline());
}

TEST(ClipSaveLifecycle, AcceptsOneSaveAtATime)
{
    ClipSaveLifecycle save;
    EXPECT_TRUE(save.begin_save(kStart + 10s));
    EXPECT_TRUE(save.saving());
    EXPECT_FALSE(save.begin_save(kStart + 20s));
    // the refused request must not push the first one's deadline back
    EXPECT_EQ(save.deadline(), kStart + 10s);
}

TEST(ClipSaveLifecycle, SavedClipEndsTheSaveOnce)
{
    ClipSaveLifecycle save;
    ASSERT_TRUE(save.begin_save(kStart + 10s));
    const auto outcome = save.on_saved();
    ASSERT_TRUE(outcome);
    EXPECT_FALSE(outcome->failure);
    EXPECT_FALSE(save.saving());
    // libobs can signal twice; the second must not become a second event
    EXPECT_FALSE(save.on_saved());
}

TEST(ClipSaveLifecycle, FailureEndsTheSaveWithItsReason)
{
    ClipSaveLifecycle save;
    ASSERT_TRUE(save.begin_save(kStart + 10s));
    const auto outcome = save.on_failed(SaveFailure::write_failed);
    ASSERT_TRUE(outcome);
    EXPECT_EQ(outcome->failure, SaveFailure::write_failed);
    EXPECT_FALSE(save.on_failed(SaveFailure::write_failed));
}

TEST(ClipSaveLifecycle, NothingToEndWhenIdle)
{
    ClipSaveLifecycle save;
    EXPECT_FALSE(save.on_saved());
    EXPECT_FALSE(save.on_failed(SaveFailure::write_failed));
    EXPECT_FALSE(save.expire(kStart + 1h));
}

// guards against: a save that libobs never finishes (it only logs failures) leaving the hotkey
// stuck on save_in_progress and the listener without an event
// expected: nothing before the deadline, timed_out at it, nothing after, and a new save accepted
// how: expires the save just before and at its deadline, then delivers the late libobs signal
TEST(ClipSaveLifecycle, WatchdogAbandonsAStalledSaveOnce)
{
    ClipSaveLifecycle save;
    ASSERT_TRUE(save.begin_save(kStart + 10s));

    EXPECT_FALSE(save.expire(kStart + 10s - 1ms));
    EXPECT_TRUE(save.saving());

    const auto outcome = save.expire(kStart + 10s);
    ASSERT_TRUE(outcome);
    EXPECT_EQ(outcome->failure, SaveFailure::timed_out);
    EXPECT_FALSE(save.saving());

    EXPECT_FALSE(save.expire(kStart + 20s));
    EXPECT_FALSE(save.on_saved());
    EXPECT_TRUE(save.begin_save(kStart + 30s));
}

// a save that is given more time expires at the new deadline, and an idle one has none to move
TEST(ClipSaveLifecycle, ExpiresAtAMovedDeadline)
{
    ClipSaveLifecycle save;
    save.set_deadline(kStart + 10s);
    EXPECT_FALSE(save.saving());

    ASSERT_TRUE(save.begin_save(kStart + 10s));
    save.set_deadline(kStart + 20s);
    EXPECT_FALSE(save.expire(kStart + 20s - 1ms));
    EXPECT_TRUE(save.expire(kStart + 20s));
}

TEST(ClipSaveLifecycle, AcceptsANewSaveAfterEachOutcome)
{
    ClipSaveLifecycle save;
    ASSERT_TRUE(save.begin_save(kStart + 10s));
    ASSERT_TRUE(save.on_saved());
    EXPECT_TRUE(save.begin_save(kStart + 20s));
    ASSERT_TRUE(save.on_failed(SaveFailure::write_failed));
    EXPECT_TRUE(save.begin_save(kStart + 30s));
}

} // namespace

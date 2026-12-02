// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/output_lifecycle.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::core::OutputState;
using sentiment::core::StopReason;
using sentiment::obs::Clock;
using sentiment::obs::OutputLifecycle;
using StartResult = OutputLifecycle::StartResult;

constexpr Clock::time_point kStart{};

// brings a lifecycle to active
void start(OutputLifecycle& output)
{
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    ASSERT_FALSE(output.finish_start());
}

TEST(OutputLifecycle, StartsStopped)
{
    const OutputLifecycle output;
    EXPECT_EQ(output.state(), OutputState::stopped);
    EXPECT_FALSE(output.deadline());
}

TEST(OutputLifecycle, SecondStartWhileStartingOrActiveIsRefused)
{
    OutputLifecycle output;
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    // the engine lets go of its mutex while libobs starts the output, so this is the only thing
    // keeping two threads from starting it twice
    EXPECT_EQ(output.begin_start(), StartResult::already_running);
    EXPECT_FALSE(output.finish_start());
    EXPECT_EQ(output.begin_start(), StartResult::already_running);
}

TEST(OutputLifecycle, IsActiveOnceStarted)
{
    OutputLifecycle output;
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    // not running yet, so status doesn't claim it is
    EXPECT_EQ(output.state(), OutputState::stopped);
    ASSERT_FALSE(output.finish_start());
    EXPECT_EQ(output.state(), OutputState::active);
}

TEST(OutputLifecycle, AbortedStartCanBeRetried)
{
    OutputLifecycle output;
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    output.abort_start();
    EXPECT_EQ(output.state(), OutputState::stopped);
    EXPECT_EQ(output.begin_start(), StartResult::reserved);
}

TEST(OutputLifecycle, StopCanOnlyBeRequestedWhileActive)
{
    OutputLifecycle output;
    EXPECT_FALSE(output.request_stop(kStart + 5s));
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    EXPECT_FALSE(output.request_stop(kStart + 5s));
    ASSERT_FALSE(output.finish_start());
    EXPECT_TRUE(output.request_stop(kStart + 5s));
    EXPECT_EQ(output.state(), OutputState::stopping);
    // a second stop is refused, so a double disarm throws not_armed
    EXPECT_FALSE(output.request_stop(kStart + 5s));
}

TEST(OutputLifecycle, StartWaitsForAStopInProgress)
{
    OutputLifecycle output;
    start(output);
    ASSERT_TRUE(output.request_stop(kStart + 5s));
    EXPECT_EQ(output.begin_start(), StartResult::stop_in_progress);
}

TEST(OutputLifecycle, RequestedStopReportsRequestedOnce)
{
    OutputLifecycle output;
    start(output);
    ASSERT_TRUE(output.request_stop(kStart + 5s));
    EXPECT_EQ(output.on_stopped(output.generation(), StopReason::requested), StopReason::requested);
    EXPECT_EQ(output.state(), OutputState::stopped);
    EXPECT_FALSE(output.deadline());
    // libobs may signal a stop more than once; the second must not become a second event
    EXPECT_FALSE(output.on_stopped(output.generation(), StopReason::requested));
}

TEST(OutputLifecycle, FailureWhileStoppingKeepsItsReason)
{
    OutputLifecycle output;
    start(output);
    ASSERT_TRUE(output.request_stop(kStart + 5s));
    // the last frames couldn't be written, so the file may be partial: the reason must say so
    EXPECT_EQ(output.on_stopped(output.generation(), StopReason::disk_full), StopReason::disk_full);
}

TEST(OutputLifecycle, StopNobodyAskedForReportsItsReason)
{
    OutputLifecycle output;
    start(output);
    EXPECT_EQ(output.on_stopped(output.generation(), StopReason::encoder_failed),
              StopReason::encoder_failed);
    EXPECT_EQ(output.state(), OutputState::stopped);
}

TEST(OutputLifecycle, StopNobodyAskedForIsNeverRequested)
{
    OutputLifecycle output;
    start(output);
    // "requested" means a disarm or stop call, and there was none
    EXPECT_EQ(output.on_stopped(output.generation(), StopReason::requested), StopReason::unknown);
}

TEST(OutputLifecycle, StopDuringStartIsReportedToTheStarter)
{
    OutputLifecycle output;
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    // libobs can report a failure before its start call returns; that is a failed start (the
    // caller throws), not a stop event
    EXPECT_FALSE(output.on_stopped(output.generation(), StopReason::encoder_failed));
    EXPECT_EQ(output.finish_start(), StopReason::encoder_failed);
    EXPECT_EQ(output.state(), OutputState::stopped);
    EXPECT_EQ(output.begin_start(), StartResult::reserved);
}

// guards against: a stop signal from an earlier run ending the next one. a watchdog can give up
// on a stop that libobs reports later; if that late signal were accepted after the output was
// started again, a healthy output would be marked stopped, with a wrong event
// expected: the late signal is ignored and the new run stays active
// how: stops run 1 with the watchdog, starts run 2, then delivers run 1's signal
TEST(OutputLifecycle, SignalFromAnEarlierRunIsIgnored)
{
    OutputLifecycle output;
    start(output);
    const auto first_run = output.generation();
    ASSERT_TRUE(output.request_stop(kStart + 5s));
    ASSERT_EQ(output.expire(kStart + 5s), StopReason::timed_out);

    start(output);
    ASSERT_NE(output.generation(), first_run);

    EXPECT_FALSE(output.on_stopped(first_run, StopReason::requested));
    EXPECT_EQ(output.state(), OutputState::active);
}

// guards against: a stop that never finishes leaving the listener without its stop event, or
// giving it two. the engine promises exactly one event within a bounded time
// expected: nothing before the deadline, timed_out at it, and nothing after
// how: expires the output just before and at its deadline, then delivers the late libobs signal
TEST(OutputLifecycle, WatchdogEndsAStalledStopOnce)
{
    OutputLifecycle output;
    start(output);
    ASSERT_TRUE(output.request_stop(kStart + 5s));
    ASSERT_EQ(output.deadline(), kStart + 5s);

    EXPECT_FALSE(output.expire(kStart + 5s - 1ms));
    EXPECT_EQ(output.state(), OutputState::stopping);

    EXPECT_EQ(output.expire(kStart + 5s), StopReason::timed_out);
    EXPECT_EQ(output.state(), OutputState::stopped);
    EXPECT_FALSE(output.deadline());

    EXPECT_FALSE(output.expire(kStart + 10s));
    EXPECT_FALSE(output.on_stopped(output.generation(), StopReason::requested));
}

TEST(OutputLifecycle, WatchdogLeavesRunningOutputsAlone)
{
    OutputLifecycle output;
    EXPECT_FALSE(output.expire(kStart + 1h));
    ASSERT_EQ(output.begin_start(), StartResult::reserved);
    EXPECT_FALSE(output.expire(kStart + 1h));
    ASSERT_FALSE(output.finish_start());
    EXPECT_FALSE(output.expire(kStart + 1h));
    EXPECT_EQ(output.state(), OutputState::active);
}

TEST(OutputLifecycle, StartsAgainAfterAStop)
{
    OutputLifecycle output;
    start(output);
    const auto first_run = output.generation();
    ASSERT_TRUE(output.request_stop(kStart + 5s));
    ASSERT_TRUE(output.on_stopped(first_run, StopReason::requested));
    EXPECT_EQ(output.begin_start(), StartResult::reserved);
    EXPECT_NE(output.generation(), first_run);
}

} // namespace

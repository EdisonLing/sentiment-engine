// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/restart_policy.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using namespace std::chrono_literals;
using sentiment::launcher::Clock;
using sentiment::launcher::RestartPolicy;

const Clock::time_point kStart{1000s};

} // namespace

// guards against: a program that can't start being restarted for ever
// expected: three restarts, each waiting twice as long, then none
// how: report failures straight after each start
TEST(RestartPolicyTest, WaitsLongerEachTimeAndThenGivesUp)
{
    RestartPolicy policy;
    EXPECT_EQ(policy.after_failure(kStart, kStart + 1s), 1000ms);
    EXPECT_EQ(policy.after_failure(kStart, kStart + 1s), 2000ms);
    EXPECT_EQ(policy.after_failure(kStart, kStart + 1s), 4000ms);
    EXPECT_FALSE(policy.after_failure(kStart, kStart + 1s));
}

TEST(RestartPolicyTest, ForgetsOldFailuresAfterAHealthyRunOrAReset)
{
    RestartPolicy policy;
    for (int i = 0; i < 3; ++i) {
        policy.after_failure(kStart, kStart + 59s);
    }
    EXPECT_EQ(policy.after_failure(kStart, kStart + 60s), 1000ms);

    for (int i = 0; i < 3; ++i) {
        policy.after_failure(kStart, kStart);
    }
    policy.reset();
    EXPECT_EQ(policy.after_failure(kStart, kStart), 1000ms);
}

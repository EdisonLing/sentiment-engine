// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/engine_locks.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <string>
#include <thread>
#include <vector>

using sentiment::platform::EngineLocks;
using sentiment::platform::InstanceLock;

namespace {

// two lock names no engine and no other test uses
std::vector<std::string> unique_names()
{
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string name =
        std::string{"Sentiment.Test."} + test->name() + "." + std::to_string(::GetCurrentProcessId());
    return {name, name + ".Dev"};
}

// tries the locks from another thread, which looks like another process to Windows
bool acquired_elsewhere(const std::vector<std::string>& names)
{
    bool acquired = false;
    std::jthread{[&] { acquired = EngineLocks{names}.acquired(); }}.join();
    return acquired;
}

} // namespace

// guards against: measuring while a recorder runs, which slows both down and spoils the numbers
// expected: refused while either kind of engine holds its lock, and allowed once it is gone
// how: hold one lock at a time, as an engine does, and try from another thread
TEST(EngineLocks, RefusesWhileAnyEngineRuns)
{
    const std::vector<std::string> names = unique_names();
    for (const std::string& name : names) {
        const InstanceLock engine{name};
        ASSERT_TRUE(engine.acquired());
        EXPECT_FALSE(acquired_elsewhere(names)) << name;
    }
    EXPECT_TRUE(acquired_elsewhere(names));
}

// guards against: a recorder that starts in the middle of a measurement
// expected: no engine gets its lock meanwhile
// how: hold them all here, and try each as an engine would
TEST(EngineLocks, KeepsEnginesFromStarting)
{
    const std::vector<std::string> names = unique_names();
    const EngineLocks locks{names};
    ASSERT_TRUE(locks.acquired());
    for (const std::string& name : names) {
        bool engine_started = true;
        std::jthread{[&] { engine_started = InstanceLock{name}.acquired(); }}.join();
        EXPECT_FALSE(engine_started) << name;
    }
}

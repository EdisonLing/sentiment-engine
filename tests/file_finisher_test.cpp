// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/file_finisher.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::obs::FileFinisher;

// waits for the condition, polling every 10 ms and giving up after 5 s
template <typename Condition>
bool wait_for(Condition condition)
{
    const auto give_up = std::chrono::steady_clock::now() + 5s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

// a list that jobs on the finisher thread append to and the test thread reads
class Log {
public:
    void add(int value)
    {
        const std::lock_guard lock(mutex_);
        values_.push_back(value);
    }
    std::vector<int> values() const
    {
        const std::lock_guard lock(mutex_);
        return values_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<int> values_;
};

TEST(FileFinisherTest, RunsJobsInOrderOnAnotherThread)
{
    Log log;
    std::atomic<bool> on_test_thread = false;
    const auto test_thread = std::this_thread::get_id();
    FileFinisher finisher;
    for (int i = 1; i <= 3; ++i) {
        finisher.submit([&, i] {
            on_test_thread = on_test_thread || std::this_thread::get_id() == test_thread;
            log.add(i);
        });
    }
    ASSERT_TRUE(wait_for([&] { return log.values().size() == 3; }));
    EXPECT_EQ(log.values(), (std::vector{1, 2, 3}));
    EXPECT_FALSE(on_test_thread);
}

// guards against: slow file work holding up the caller, which on the engine is the event thread
// expected: submit returns at once while a job runs for 300 ms
// how: submit a sleeping job and time the call
TEST(FileFinisherTest, DoesNotBlockTheCallerWhileAJobRuns)
{
    Log log;
    FileFinisher finisher;
    const auto before = std::chrono::steady_clock::now();
    finisher.submit([&] {
        std::this_thread::sleep_for(300ms);
        log.add(1);
    });
    finisher.submit([&] { log.add(2); });
    EXPECT_LT(std::chrono::steady_clock::now() - before, 100ms);
    ASSERT_TRUE(wait_for([&] { return log.values().size() == 2; }));
}

TEST(FileFinisherTest, DestroyingItRunsTheJobsWaiting)
{
    Log log;
    {
        FileFinisher finisher;
        finisher.submit([&] {
            std::this_thread::sleep_for(100ms);
            log.add(1);
        });
        finisher.submit([&] { log.add(2); });
    }
    EXPECT_EQ(log.values(), (std::vector{1, 2}));
}

// guards against: a throwing job ending the thread (or the program), so no later file is finished
// expected: the next job still runs
// how: the first job throws, then a second is submitted
TEST(FileFinisherTest, KeepsWorkingAfterAJobThrows)
{
    Log log;
    FileFinisher finisher;
    finisher.submit([] { throw std::runtime_error{"job failed"}; });
    finisher.submit([&] { log.add(1); });
    ASSERT_TRUE(wait_for([&] { return log.values().size() == 1; }));
}

} // namespace

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/event_thread.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::obs::Clock;
using sentiment::obs::EventThread;

// waits for the condition, polling every 10 ms and giving up after 5 s
template <typename Condition>
bool wait_for(Condition condition)
{
    const auto give_up = Clock::now() + 5s;
    while (!condition()) {
        if (Clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

// a list that tasks on the event thread append to and the test thread reads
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

    bool has_count(std::size_t count) const { return values().size() >= count; }

private:
    mutable std::mutex mutex_;
    std::vector<int> values_;
};

TEST(EventThread, RunsTasksOnItsOwnThreadInOrder)
{
    Log log;
    std::atomic<bool> on_own_thread{true};
    {
        EventThread events;
        for (int i = 0; i < 5; ++i) {
            events.post([&, i] {
                if (!events.on_thread()) {
                    on_own_thread = false;
                }
                log.add(i);
            });
        }
        ASSERT_TRUE(wait_for([&] { return log.has_count(5); }));
        EXPECT_FALSE(events.on_thread());
    }
    EXPECT_TRUE(on_own_thread);
    EXPECT_EQ(log.values(), (std::vector<int>{0, 1, 2, 3, 4}));
}

TEST(EventThread, TimerRunsNotBeforeItsDelay)
{
    EventThread events;
    std::promise<Clock::time_point> ran;
    const auto posted = Clock::now();
    events.post_after(100ms, [&] { ran.set_value(Clock::now()); });
    auto result = ran.get_future();
    ASSERT_EQ(result.wait_for(5s), std::future_status::ready);
    EXPECT_GE(result.get() - posted, 100ms);
}

// guards against: a timer that is posted while the thread sleeps for a later one waiting for the
// later one. a watchdog posted after a long one must still fire on time
// expected: the 20 ms timer runs promptly although the thread was sleeping towards 10 minutes
// how: posts a 10 minute timer, lets the thread go to sleep, then posts a 20 ms one
TEST(EventThread, EarlierTimerWakesAThreadSleepingOnALaterOne)
{
    EventThread events;
    Log log;
    events.post_after(10min, [&] { log.add(1); });
    std::this_thread::sleep_for(100ms);
    events.post_after(20ms, [&] { log.add(2); });
    EXPECT_TRUE(wait_for([&] { return log.has_count(1); }));
    EXPECT_EQ(log.values(), std::vector<int>{2});
}

TEST(EventThread, TimersRunInDeadlineOrder)
{
    EventThread events;
    Log log;
    events.post_after(120ms, [&] { log.add(3); });
    events.post_after(40ms, [&] { log.add(1); });
    events.post_after(80ms, [&] { log.add(2); });
    ASSERT_TRUE(wait_for([&] { return log.has_count(3); }));
    EXPECT_EQ(log.values(), (std::vector<int>{1, 2, 3}));
}

// guards against: a watchdog that was cancelled because its output stopped in time still firing
// and reporting a second event
// expected: cancel returns true and the task never runs
// how: cancels a timer, then waits for a later timer, which would run after the cancelled one
TEST(EventThread, CancelledTimerNeverRuns)
{
    EventThread events;
    Log log;
    const auto cancelled = events.post_after(40ms, [&] { log.add(1); });
    events.post_after(150ms, [&] { log.add(2); });
    EXPECT_TRUE(events.cancel(cancelled));
    ASSERT_TRUE(wait_for([&] { return log.has_count(1); }));
    EXPECT_EQ(log.values(), std::vector<int>{2});
}

TEST(EventThread, CancelAfterTheTimerRanReturnsFalse)
{
    EventThread events;
    Log log;
    const auto id = events.post_after(1ms, [&] { log.add(1); });
    ASSERT_TRUE(wait_for([&] { return log.has_count(1); }));
    EXPECT_FALSE(events.cancel(id));
    EXPECT_FALSE(events.cancel(id + 1000));
}

TEST(EventThread, TaskMayPostAndCancelFromInsideTheThread)
{
    EventThread events;
    Log log;
    const auto later = events.post_after(10min, [&] { log.add(99); });
    events.post([&] {
        log.add(1);
        events.post([&] { log.add(2); });
        events.cancel(later);
    });
    ASSERT_TRUE(wait_for([&] { return log.has_count(2); }));
    EXPECT_EQ(log.values(), (std::vector<int>{1, 2}));
}

// guards against: one listener that throws killing the thread, so no later event is delivered
// expected: the thread carries on with the next task
// how: posts a task that throws, then one that records
TEST(EventThread, ThrowingTaskDoesNotEndTheThread)
{
    EventThread events;
    Log log;
    events.post([] { throw std::runtime_error("listener failed"); });
    events.post([&] { log.add(1); });
    EXPECT_TRUE(wait_for([&] { return log.has_count(1); }));
}

// guards against: events accepted before shutdown being lost, or a long timer holding shutdown up
// expected: queued tasks all run, a pending timer is dropped, and the destructor returns at once
// how: holds the thread inside a task, queues work and a 10 minute timer, then destroys it
TEST(EventThread, DestructorRunsQueuedTasksAndDropsTimers)
{
    Log log;
    std::promise<void> release;
    std::promise<void> inside;
    auto released = release.get_future().share();
    {
        EventThread events;
        events.post([&] {
            inside.set_value();
            released.wait();
        });
        ASSERT_EQ(inside.get_future().wait_for(5s), std::future_status::ready);
        events.post([&] { log.add(1); });
        events.post([&] { log.add(2); });
        events.post_after(10min, [&] { log.add(99); });
        release.set_value();
    }
    EXPECT_EQ(log.values(), (std::vector<int>{1, 2}));
}

} // namespace

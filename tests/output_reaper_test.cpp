// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/output_reaper.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::obs::Output;
using sentiment::obs::OutputReaper;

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

// the names of the outputs destroyed so far, in order
class DestroyLog {
public:
    void add(int id)
    {
        const std::lock_guard lock(mutex_);
        ids_.push_back(id);
    }
    std::vector<int> ids() const
    {
        const std::lock_guard lock(mutex_);
        return ids_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<int> ids_;
};

// an output that does nothing but take its time to be destroyed and record that it was
class SlowToDestroyOutput final : public Output {
public:
    SlowToDestroyOutput(int id, DestroyLog& log, std::chrono::milliseconds delay, std::thread::id* destroyed_on = nullptr)
        : id_{id}
        , log_{log}
        , delay_{delay}
        , destroyed_on_{destroyed_on}
    {
    }
    ~SlowToDestroyOutput() override
    {
        std::this_thread::sleep_for(delay_);
        if (destroyed_on_) {
            *destroyed_on_ = std::this_thread::get_id();
        }
        log_.add(id_);
    }
    std::optional<std::string> start() override { return std::nullopt; }
    bool use_fallback_encoder() override { return false; }
    void stop() override {}

private:
    int id_;
    DestroyLog& log_;
    std::chrono::milliseconds delay_;
    std::thread::id* destroyed_on_;
};

TEST(OutputReaperTest, DestroysOutputsInOrderThenCallsDone)
{
    DestroyLog log;
    std::vector<int> done_order;
    std::mutex done_mutex;
    {
        OutputReaper reaper;
        for (int id = 1; id <= 3; ++id) {
            reaper.submit(std::make_unique<SlowToDestroyOutput>(id, log, 10ms), [&, id] {
                // the output is already gone when its callback runs
                EXPECT_EQ(log.ids().size(), static_cast<std::size_t>(id));
                const std::lock_guard lock(done_mutex);
                done_order.push_back(id);
            });
        }
    }
    EXPECT_EQ(log.ids(), (std::vector{1, 2, 3}));
    EXPECT_EQ(done_order, (std::vector{1, 2, 3}));
}

// guards against: a slow destroy holding up the caller, which on the engine is the event thread
// that runs every timer and event
// expected: submit returns at once and the destroy happens on another thread
// how: submit an output that takes 300 ms to destroy and time the call
TEST(OutputReaperTest, DoesNotBlockTheCallerWhileDestroying)
{
    DestroyLog log;
    std::thread::id destroyed_on;
    OutputReaper reaper;

    const auto before = std::chrono::steady_clock::now();
    reaper.submit(std::make_unique<SlowToDestroyOutput>(1, log, 300ms, &destroyed_on), {});
    EXPECT_LT(std::chrono::steady_clock::now() - before, 100ms);

    ASSERT_TRUE(wait_for([&] { return !log.ids().empty(); }));
    EXPECT_NE(destroyed_on, std::this_thread::get_id());
}

TEST(OutputReaperTest, DestroyingTheReaperFinishesTheOutputsWaiting)
{
    DestroyLog log;
    std::atomic<int> done_calls = 0;
    {
        OutputReaper reaper;
        reaper.submit(std::make_unique<SlowToDestroyOutput>(1, log, 100ms), [&] { ++done_calls; });
        reaper.submit(std::make_unique<SlowToDestroyOutput>(2, log, 10ms), [&] { ++done_calls; });
    }
    EXPECT_EQ(log.ids(), (std::vector{1, 2}));
    EXPECT_EQ(done_calls, 2);
}

// guards against: a throwing done callback ending the thread (or the program), so no later output
// is ever destroyed
// expected: the next output is still destroyed
// how: the first output's callback throws, then a second output is submitted
TEST(OutputReaperTest, KeepsWorkingAfterADoneCallbackThrows)
{
    DestroyLog log;
    OutputReaper reaper;
    reaper.submit(std::make_unique<SlowToDestroyOutput>(1, log, 0ms), [] { throw std::runtime_error{"done failed"}; });
    reaper.submit(std::make_unique<SlowToDestroyOutput>(2, log, 0ms), {});

    ASSERT_TRUE(wait_for([&] { return log.ids().size() == 2; }));
}

} // namespace

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/output_lifecycle.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace sentiment::obs {

// one thread that runs the engine's listener callbacks and watchdog timers, one task at a time in
// the order given. libobs calls our signal handlers while holding its own locks, so a handler
// only records what happened and posts here; everything that may take our locks or call libobs
// again happens on this thread, with those locks released
class EventThread {
public:
    using Task = std::function<void()>;
    using TimerId = std::uint64_t;

    // starts the thread
    EventThread();

    // runs the tasks already posted, drops the timers that haven't fired, and joins the thread.
    // tasks posted by those tasks run too. nothing may post from another thread by then
    ~EventThread();

    EventThread(const EventThread&) = delete;
    EventThread& operator=(const EventThread&) = delete;

    // runs the task on the thread, after the ones posted before it. safe from any thread, and
    // never blocks on a running task
    void post(Task task);

    // runs the task once after the delay, unless cancelled first. due timers run in the order of
    // their deadlines, and a posted task already waiting runs before them
    TimerId post_after(Clock::duration delay, Task task);

    // cancels a timer; false if it already started or was cancelled. a task that is running
    // isn't stopped
    bool cancel(TimerId id);

    // whether the caller is the event thread; for code that must not wait on it from itself
    bool on_thread() const;

private:
    // the thread's loop: runs the next task, due timer, or waits for one
    void run(std::stop_token stop);

    struct Timer {
        TimerId id;
        Task task;
    };

    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Task> queue_;
    // keyed by deadline; equal deadlines keep the order they were added in
    std::multimap<Clock::time_point, Timer> timers_;
    TimerId next_timer_ = 1;
    // bumped on every change, so a waiting thread knows its wait deadline may be out of date
    std::uint64_t changes_ = 0;
    // last member: the thread starts using the others as soon as it exists
    std::jthread thread_;
};

} // namespace sentiment::obs

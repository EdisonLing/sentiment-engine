// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/event_thread.hpp"

#include <utility>

namespace sentiment::obs {

// starts the thread
EventThread::EventThread() : thread_([this](std::stop_token stop) { run(stop); })
{
}

// the jthread asks the loop to stop and joins it
EventThread::~EventThread() = default;

// queues the task
void EventThread::post(Task task)
{
    {
        const std::lock_guard lock(mutex_);
        queue_.push_back(std::move(task));
        ++changes_;
    }
    wake_.notify_all();
}

// adds a timer
EventThread::TimerId EventThread::post_after(Clock::duration delay, Task task)
{
    TimerId id = 0;
    {
        const std::lock_guard lock(mutex_);
        id = next_timer_++;
        timers_.emplace(Clock::now() + delay, Timer{id, std::move(task)});
        ++changes_;
    }
    wake_.notify_all();
    return id;
}

// removes a timer that hasn't started
bool EventThread::cancel(TimerId id)
{
    const std::lock_guard lock(mutex_);
    for (auto it = timers_.begin(); it != timers_.end(); ++it) {
        if (it->second.id == id) {
            timers_.erase(it);
            ++changes_;
            return true;
        }
    }
    return false;
}

// compares the caller's thread with ours
bool EventThread::on_thread() const
{
    return std::this_thread::get_id() == thread_.get_id();
}

// runs queued tasks first, then due timers; on stop it ends once the queue is empty
void EventThread::run(std::stop_token stop)
{
    std::unique_lock lock(mutex_);
    for (;;) {
        Task task;
        if (!queue_.empty()) {
            task = std::move(queue_.front());
            queue_.pop_front();
        } else if (!timers_.empty() && timers_.begin()->first <= Clock::now()) {
            task = std::move(timers_.begin()->second.task);
            timers_.erase(timers_.begin());
        } else if (stop.stop_requested()) {
            return;
        } else {
            // sleep until something changes or the first timer is due; the change counter makes
            // a new earlier timer wake the wait instead of being missed
            const std::uint64_t seen = changes_;
            const auto changed = [&] { return changes_ != seen; };
            if (timers_.empty()) {
                wake_.wait(lock, stop, changed);
            } else {
                wake_.wait_until(lock, stop, timers_.begin()->first, changed);
            }
            continue;
        }

        lock.unlock();
        try {
            task();
        } catch (...) {
            // a throwing task must not end the thread that every later event depends on
        }
        lock.lock();
    }
}

} // namespace sentiment::obs

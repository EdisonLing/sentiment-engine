// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/output_reaper.hpp"

#include <utility>

namespace sentiment::obs {

// starts the thread
OutputReaper::OutputReaper() : thread_([this](std::stop_token stop) { run(stop); })
{
}

// the jthread asks the loop to stop and joins it, after it has emptied the queue
OutputReaper::~OutputReaper() = default;

// queues the output
void OutputReaper::submit(std::unique_ptr<Output> output, Done done)
{
    {
        const std::lock_guard lock(mutex_);
        queue_.push_back(Item{std::move(output), std::move(done)});
    }
    wake_.notify_all();
}

// destroys queued outputs in order; on stop it ends once the queue is empty
void OutputReaper::run(std::stop_token stop)
{
    std::unique_lock lock(mutex_);
    for (;;) {
        if (queue_.empty()) {
            if (stop.stop_requested()) {
                return;
            }
            wake_.wait(lock, stop, [this] { return !queue_.empty(); });
            continue;
        }
        Item item = std::move(queue_.front());
        queue_.pop_front();

        lock.unlock();
        item.output.reset();
        try {
            if (item.done) {
                item.done();
            }
        } catch (...) {
            // a throwing callback must not end the thread that every later destroy depends on
        }
        lock.lock();
    }
}

} // namespace sentiment::obs

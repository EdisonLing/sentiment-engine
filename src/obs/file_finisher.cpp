// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/file_finisher.hpp"

#include <utility>

namespace sentiment::obs {

// starts the thread
FileFinisher::FileFinisher() : thread_([this](std::stop_token stop) { run(stop); })
{
}

// the jthread asks the loop to stop and joins it, after it has emptied the queue
FileFinisher::~FileFinisher() = default;

// queues the job
void FileFinisher::submit(Job job)
{
    {
        const std::lock_guard lock(mutex_);
        queue_.push_back(std::move(job));
    }
    wake_.notify_all();
}

// runs queued jobs in order; on stop it ends once the queue is empty
void FileFinisher::run(std::stop_token stop)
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
        Job job = std::move(queue_.front());
        queue_.pop_front();

        lock.unlock();
        try {
            job();
        } catch (...) {
            // a throwing job must not end the thread that every later file depends on
        }
        lock.lock();
    }
}

} // namespace sentiment::obs

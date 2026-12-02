// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace sentiment::obs {

// one thread that does the file work after a clip or recording is finished (reading its length,
// taking the audio out of it), one job at a time in the order given. that work reads and writes
// whole files and can take seconds, so it never runs on the event thread or the reaper, which
// keep timers, events and output destruction going
class FileFinisher {
public:
    using Job = std::function<void()>;

    // starts the thread
    FileFinisher();

    // runs the jobs still waiting and joins the thread
    ~FileFinisher();

    FileFinisher(const FileFinisher&) = delete;
    FileFinisher& operator=(const FileFinisher&) = delete;

    // runs the job on the thread. safe from any thread, and never blocks on a job in progress
    void submit(Job job);

private:
    // the thread's loop: runs the next job, or waits for one
    void run(std::stop_token stop);

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Job> queue_;
    // last member: the thread starts using the others as soon as it exists
    std::jthread thread_;
};

} // namespace sentiment::obs

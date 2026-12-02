// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/output.hpp"

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace sentiment::obs {

// one thread that destroys outputs, one at a time in the order given. destroying a libobs output
// joins its muxer thread and can take long, or never end if libobs hangs; doing that here keeps
// the event thread, and so every timer and event, running
class OutputReaper {
public:
    using Done = std::function<void()>;

    // starts the thread
    OutputReaper();

    // destroys the outputs still waiting, runs their done callbacks, and joins the thread
    ~OutputReaper();

    OutputReaper(const OutputReaper&) = delete;
    OutputReaper& operator=(const OutputReaper&) = delete;

    // destroys the output on the thread, then calls done there. safe from any thread, and never
    // blocks on a destroy in progress
    void submit(std::unique_ptr<Output> output, Done done);

private:
    // the thread's loop: destroys the next output, or waits for one
    void run(std::stop_token stop);

    struct Item {
        std::unique_ptr<Output> output;
        Done done;
    };

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Item> queue_;
    // last member: the thread starts using the others as soon as it exists
    std::jthread thread_;
};

} // namespace sentiment::obs

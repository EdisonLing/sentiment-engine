// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "platform/monitors.hpp"

#include <atomic>
#include <thread>

namespace sentiment::benchmark {

// covers a monitor with slowly moving stripes, drawn as often as it shows a picture. a screen on
// which nothing moves is hardly captured at all, and this one is the same for every run. it never
// takes the focus, but clicks don't reach what is under it
class MovingPicture {
public:
    // shows the stripes; throws std::runtime_error if Windows can't
    explicit MovingPicture(const platform::DesktopArea& monitor);

    // takes them away
    ~MovingPicture();

    MovingPicture(const MovingPicture&) = delete;
    MovingPicture& operator=(const MovingPicture&) = delete;

private:
    // the thread that owns the window; tells shown_ once it is there or can't be
    void run(platform::DesktopArea monitor);

    enum class State { starting, shown, failed };
    std::atomic<State> state_ = State::starting;
    std::atomic<bool> stop_ = false;
    // last, as it uses the others
    std::thread thread_;
};

} // namespace sentiment::benchmark

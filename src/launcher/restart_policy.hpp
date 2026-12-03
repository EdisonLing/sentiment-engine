// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <optional>

namespace sentiment::launcher {

using Clock = std::chrono::steady_clock;

// a run at least this long counts as healthy, so the failures before it are forgotten
inline constexpr std::chrono::seconds kHealthyRun{60};

// restarts allowed in a row before giving up, so a program that can't start doesn't loop for ever
inline constexpr int kRestartLimit = 3;

// the pause before the first restart; each one after waits twice as long
inline constexpr std::chrono::seconds kFirstRestartDelay{1};

// decides whether, and how soon, a program that crashed is started again
class RestartPolicy {
public:
    // the delay before restarting a program that ran from started until it failed at ended, or
    // nullopt to give up
    std::optional<std::chrono::milliseconds> after_failure(Clock::time_point started, Clock::time_point ended);

    // forgets past failures, for when the user asks to try again
    void reset();

private:
    int failures_ = 0;
};

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/restart_policy.hpp"

namespace sentiment::launcher {

// failures only add up while the runs between them are short
std::optional<std::chrono::milliseconds> RestartPolicy::after_failure(Clock::time_point started,
                                                                      Clock::time_point ended)
{
    if (ended - started >= kHealthyRun) {
        failures_ = 0;
    }
    if (failures_ >= kRestartLimit) {
        return std::nullopt;
    }
    return kFirstRestartDelay * (1 << failures_++);
}

// as if nothing had failed yet
void RestartPolicy::reset()
{
    failures_ = 0;
}

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/output_lifecycle.hpp"

#include <utility>

namespace sentiment::obs {

// stopped -> starting
OutputLifecycle::StartResult OutputLifecycle::begin_start()
{
    switch (phase_) {
    case Phase::starting:
    case Phase::active:
        return StartResult::already_running;
    case Phase::stopping:
        return StartResult::stop_in_progress;
    case Phase::stopped:
        break;
    }
    phase_ = Phase::starting;
    ++generation_;
    early_stop_.reset();
    return StartResult::reserved;
}

// starting -> active, or stopped when libobs already reported a stop
std::optional<core::StopReason> OutputLifecycle::finish_start()
{
    if (phase_ != Phase::starting) {
        return std::nullopt;
    }
    if (early_stop_) {
        phase_ = Phase::stopped;
        return std::exchange(early_stop_, std::nullopt);
    }
    phase_ = Phase::active;
    return std::nullopt;
}

// starting -> stopped
void OutputLifecycle::abort_start()
{
    if (phase_ == Phase::starting) {
        phase_ = Phase::stopped;
        early_stop_.reset();
    }
}

// the current run
std::uint64_t OutputLifecycle::generation() const
{
    return generation_;
}

// active -> stopping
bool OutputLifecycle::request_stop(Clock::time_point deadline)
{
    if (phase_ != Phase::active) {
        return false;
    }
    phase_ = Phase::stopping;
    deadline_ = deadline;
    return true;
}

// any running phase -> stopped, once per run
std::optional<core::StopReason> OutputLifecycle::on_stopped(std::uint64_t generation,
                                                            core::StopReason reason)
{
    if (generation != generation_) {
        return std::nullopt;
    }
    switch (phase_) {
    case Phase::stopped:
        return std::nullopt;
    case Phase::starting:
        // finish_start hands this to the caller that is starting the output
        early_stop_ = reason;
        return std::nullopt;
    case Phase::active:
        // nobody asked for this stop, so "requested" would be wrong
        phase_ = Phase::stopped;
        return reason == core::StopReason::requested ? core::StopReason::unknown : reason;
    case Phase::stopping:
        phase_ = Phase::stopped;
        deadline_.reset();
        return reason;
    }
    return std::nullopt;
}

// stopping -> stopped when the deadline has passed
std::optional<core::StopReason> OutputLifecycle::expire(Clock::time_point now)
{
    if (phase_ != Phase::stopping || !deadline_ || now < *deadline_) {
        return std::nullopt;
    }
    phase_ = Phase::stopped;
    deadline_.reset();
    return core::StopReason::timed_out;
}

// when the watchdog runs next
std::optional<Clock::time_point> OutputLifecycle::deadline() const
{
    return deadline_;
}

// what status reports
core::OutputState OutputLifecycle::state() const
{
    switch (phase_) {
    case Phase::active:
        return core::OutputState::active;
    case Phase::stopping:
        return core::OutputState::stopping;
    case Phase::stopped:
    case Phase::starting:
        break;
    }
    return core::OutputState::stopped;
}

} // namespace sentiment::obs

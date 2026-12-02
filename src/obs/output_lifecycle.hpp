// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"

#include <chrono>
#include <cstdint>
#include <optional>

namespace sentiment::obs {

using Clock = std::chrono::steady_clock;

// the state of one output (the replay buffer or a recording) and the rules for moving between
// states, with no libobs calls and no clock of its own: callers pass the time in, so every rule
// can be tested directly. it is not thread-safe; the engine guards it with its mutex.
// guarantees: an output ends in exactly one report, either the failed start or a stop event, and
// a signal from an earlier run of the output (a late stop after a watchdog gave up) is ignored
class OutputLifecycle {
public:
    // whether a start may begin
    enum class StartResult {
        // the output is reserved as starting; finish it with finish_start or abort_start
        reserved,
        // already starting or active
        already_running,
        // a stop is still in progress; wait for it and try again
        stop_in_progress,
    };

    // reserves the output for a start. the engine releases its mutex while libobs starts the
    // output, so this is what stops a second start from beginning in the meantime
    StartResult begin_start();

    // the output started: starting -> active. returns the reason if it already stopped by itself
    // during the start (libobs reported the stop before the start call returned); the output is
    // then stopped and the caller reports the failed start, with no stop event
    std::optional<core::StopReason> finish_start();

    // libobs refused the start: starting -> stopped, with no stop event
    void abort_start();

    // marks the current run of the output; stop signals carry it back so stale ones can be told
    // apart. changes on every begin_start
    std::uint64_t generation() const;

    // a stop was requested: active -> stopping, and the watchdog gives up at deadline. false if
    // the output isn't active (stopped, still starting, or already stopping)
    bool request_stop(Clock::time_point deadline);

    // libobs reported that the run stopped. returns the reason to report as the stop event, once:
    // empty for a stale generation, a repeat, or a stop during a start (see finish_start). a stop
    // nobody asked for never reports requested, since the reason must say why it stopped
    std::optional<core::StopReason> on_stopped(std::uint64_t generation, core::StopReason reason);

    // the watchdog: when a requested stop is still not done at its deadline, forces the output to
    // stopped and returns timed_out as the reason to report; empty otherwise
    std::optional<core::StopReason> expire(Clock::time_point now);

    // when the watchdog must run next, if a stop is in progress
    std::optional<Clock::time_point> deadline() const;

    // starting counts as stopped: nothing is running yet that status could report
    core::OutputState state() const;

private:
    enum class Phase {
        stopped,
        starting,
        active,
        stopping,
    };

    Phase phase_ = Phase::stopped;
    std::uint64_t generation_ = 0;
    // a stop signal that arrived while starting
    std::optional<core::StopReason> early_stop_;
    std::optional<Clock::time_point> deadline_;
};

} // namespace sentiment::obs

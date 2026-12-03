// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "launcher/restart_policy.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace sentiment::launcher {

// how long to wait before asking a program to stop again
inline constexpr std::chrono::seconds kStopRetryDelay{1};

// a program the supervisor looks after
class Program {
public:
    virtual ~Program() = default;

    // starts it, or takes over a copy that is already running; throws a std::exception if it
    // can't
    virtual void start() = 0;

    // nullopt while it runs, otherwise what it ended with; only called after start
    virtual std::optional<std::uint32_t> exit_code() = 0;

    // asks it to finish its work and end. false if it couldn't be asked yet (or it refused for
    // now), so it is worth asking again; may not throw
    virtual bool request_stop() noexcept = 0;

    // ends it at once
    virtual void terminate() noexcept = 0;
};

// what a supervised program is doing
enum class ProgramState {
    // not running, and not meant to be
    stopped,
    running,
    // it failed and will be started again shortly
    restarting,
    // asked to stop and not gone yet
    stopping,
    // it keeps failing, so it is left alone until the user asks again
    failed,
};

// keeps one program running: restarts it when it crashes, leaves it stopped when it ends by
// itself with success (someone asked it to), and stops it on request, ending it by force if it
// takes too long. it has no thread and reads no clock: the owner calls update() often, passing the
// time. problems are described to report
class ProgramSupervisor {
public:
    // name is used in reports; stop_timeout is how long a stop may take before the program is
    // ended by force
    ProgramSupervisor(std::string name, Program& program, std::chrono::milliseconds stop_timeout,
                      std::function<void(const std::string&)> report);

    // starts the program, or tries again after it failed; does nothing if it is running
    void start(Clock::time_point now);

    // asks the program to stop; it is not restarted
    void stop(Clock::time_point now);

    // notices that the program ended, restarts it when due and ends one that won't stop
    void update(Clock::time_point now);

    ProgramState state() const { return state_; }

private:
    // starts the program once, treating an error like a crash
    void launch(Clock::time_point now);

    // restarts later, or gives up
    void failed_run(Clock::time_point now, const std::string& what);

    std::string name_;
    Program& program_;
    std::chrono::milliseconds stop_timeout_;
    std::function<void(const std::string&)> report_;
    RestartPolicy policy_;
    ProgramState state_ = ProgramState::stopped;
    Clock::time_point started_{};
    // when to restart, or when to give up waiting for a stop
    Clock::time_point deadline_{};
    // whether the stop request got through, and if not, when to try again
    bool asked_to_stop_ = false;
    Clock::time_point ask_again_{};
};

} // namespace sentiment::launcher

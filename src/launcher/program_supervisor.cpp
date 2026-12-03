// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/program_supervisor.hpp"

#include "platform/process.hpp"

#include <exception>
#include <utility>

namespace sentiment::launcher {

// nothing is started until start()
ProgramSupervisor::ProgramSupervisor(std::string name, Program& program, std::chrono::milliseconds stop_timeout,
                                     std::function<void(const std::string&)> report)
    : name_{std::move(name)}
    , program_{program}
    , stop_timeout_{stop_timeout}
    , report_{std::move(report)}
{
}

// a fresh start gets a fresh count of failures
void ProgramSupervisor::start(Clock::time_point now)
{
    if (state_ == ProgramState::running || state_ == ProgramState::stopping) {
        return;
    }
    policy_.reset();
    launch(now);
}

// a program waiting to be restarted isn't running, so there is nothing to ask
void ProgramSupervisor::stop(Clock::time_point now)
{
    if (state_ == ProgramState::running) {
        state_ = ProgramState::stopping;
        deadline_ = now + stop_timeout_;
        ask_again_ = now + kStopRetryDelay;
        asked_to_stop_ = program_.request_stop();
    } else if (state_ != ProgramState::stopping) {
        state_ = ProgramState::stopped;
    }
}

// one step of whatever the current state is waiting for
void ProgramSupervisor::update(Clock::time_point now)
{
    if (state_ == ProgramState::restarting) {
        if (now >= deadline_) {
            launch(now);
        }
        return;
    }
    if (state_ != ProgramState::running && state_ != ProgramState::stopping) {
        return;
    }
    const std::optional<std::uint32_t> code = program_.exit_code();
    if (state_ == ProgramState::stopping) {
        if (code) {
            state_ = ProgramState::stopped;
        } else if (now >= deadline_) {
            report_(name_ + " didn't stop in time and is being ended");
            program_.terminate();
            deadline_ = now + stop_timeout_;
        } else if (!asked_to_stop_ && now >= ask_again_) {
            ask_again_ = now + kStopRetryDelay;
            asked_to_stop_ = program_.request_stop();
        }
        return;
    }
    if (!code) {
        return;
    }
    if (*code == 0) {
        state_ = ProgramState::stopped;
    } else if (*code == platform::kAlreadyRunningExitCode) {
        state_ = ProgramState::failed;
        report_(name_ + " is already running somewhere the launcher can't manage");
    } else if (*code == platform::kUnusableSettingsExitCode) {
        state_ = ProgramState::failed;
        report_(name_ + " can't use its settings file: see its log, fix the file, then restart it");
    } else {
        failed_run(now, "ended with code " + std::to_string(*code));
    }
}

// a program that can't even start is retried like one that crashed at once
void ProgramSupervisor::launch(Clock::time_point now)
{
    started_ = now;
    try {
        program_.start();
        state_ = ProgramState::running;
    } catch (const std::exception& error) {
        failed_run(now, std::string{"couldn't start: "} + error.what());
    }
}

// the policy decides between another try and giving up
void ProgramSupervisor::failed_run(Clock::time_point now, const std::string& what)
{
    if (const auto delay = policy_.after_failure(started_, now)) {
        state_ = ProgramState::restarting;
        deadline_ = now + *delay;
        report_(name_ + " " + what + "; restarting");
    } else {
        state_ = ProgramState::failed;
        report_(name_ + " " + what + "; giving up after repeated failures");
    }
}

} // namespace sentiment::launcher

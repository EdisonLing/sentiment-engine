// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "launcher/program_supervisor.hpp"
#include "platform/process.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sentiment::launcher {

// how one of our programs is run
struct WindowsProgramSettings {
    std::filesystem::path executable;
    // its arguments and whether it ends with the launcher; it starts in its own folder, which is
    // where libobs looks for its files
    platform::LaunchOptions launch;
    // asks a running copy to stop, returning false or throwing if it should be asked again;
    // empty to end it at once, for a program with nothing to save
    std::function<bool()> ask_to_stop;
    // the pid of a copy that may already be running; empty or nullopt if none is known
    std::function<std::optional<std::uint32_t>()> running_pid;
};

// a Program that is a real Windows process
class WindowsProgram : public Program {
public:
    explicit WindowsProgram(WindowsProgramSettings settings);

    // takes over a running copy of the same executable if there is one, otherwise starts one
    void start() override;

    // the arguments the next start() uses
    void set_arguments(std::vector<std::wstring> arguments);

    // nullopt while it runs
    std::optional<std::uint32_t> exit_code() override;

    // asks it to stop, or ends it if there is no way to ask. a program that can be asked is never
    // ended here: it may be saving something, so only the supervisor's timeout forces it
    bool request_stop() noexcept override;

    // ends the process
    void terminate() noexcept override;

private:
    WindowsProgramSettings settings_;
    std::optional<platform::ProcessHandle> process_;
};

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/windows_program.hpp"

#include <exception>
#include <system_error>
#include <utility>

namespace sentiment::launcher {

// keeps how to run it
WindowsProgram::WindowsProgram(WindowsProgramSettings settings)
    : settings_{std::move(settings)}
{
}

// the pid alone isn't trusted: Windows reuses them, so the executable has to match too
void WindowsProgram::start()
{
    process_.reset();
    if (settings_.running_pid) {
        if (const std::optional<std::uint32_t> pid = settings_.running_pid()) {
            if (auto running = platform::ProcessHandle::open(*pid)) {
                std::error_code error;
                if (!running->wait_for_exit(std::chrono::milliseconds{0}) &&
                    std::filesystem::equivalent(running->program_path(), settings_.executable, error)) {
                    process_ = std::move(running);
                    return;
                }
            }
        }
    }
    platform::LaunchOptions options = settings_.launch;
    options.working_directory = settings_.executable.parent_path();
    process_ = platform::ProcessHandle::start(settings_.executable, options);
}

// a running copy keeps the ones it has
void WindowsProgram::set_arguments(std::vector<std::wstring> arguments)
{
    settings_.launch.arguments = std::move(arguments);
}

// asked of the handle, which stays valid after the process ends
std::optional<std::uint32_t> WindowsProgram::exit_code()
{
    return process_ ? process_->exit_code() : std::optional<std::uint32_t>{0};
}

// a failure to ask (not listening yet, or busy) is answered with false, to be asked again
bool WindowsProgram::request_stop() noexcept
{
    if (!settings_.ask_to_stop) {
        terminate();
        return true;
    }
    try {
        return settings_.ask_to_stop();
    } catch (const std::exception&) {
        return false;
    }
}

// nothing to do if it was never started
void WindowsProgram::terminate() noexcept
{
    if (process_) {
        process_->terminate();
    }
}

} // namespace sentiment::launcher

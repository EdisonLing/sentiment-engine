// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::platform {

// id the OS gave this process; lets clients check whether the engine in a discovery file is alive
std::uint32_t current_process_id();

// full path of this process's executable; files shipped next to it are found from here
std::filesystem::path executable_path();

// exit code of a program that did nothing because another copy of it is already running, so
// whoever started it can tell that apart from a failure
inline constexpr int kAlreadyRunningExitCode = 3;

// exit code of an engine that can't use its settings file, which starting it again won't fix
inline constexpr int kUnusableSettingsExitCode = 4;

// how a program is started
struct LaunchOptions {
    // the folder it starts in; empty for this process's
    std::filesystem::path working_directory;
    std::vector<std::wstring> arguments;
    // end it when this process ends, even by a crash
    bool end_with_parent = false;
};

// open handle to a process, for waiting until it exits; while the handle is open the OS can't
// give the pid to another process, so open it before asking the process to exit
class ProcessHandle {
public:
    // opens the process with this pid; nullopt if no such process exists or it can't be opened
    static std::optional<ProcessHandle> open(std::uint32_t pid);

    // the same with no right to end it, for programs that aren't ours: it asks for as little as
    // possible, as games that guard against cheating look at what opens them
    static std::optional<ProcessHandle> open_to_wait(std::uint32_t pid);

    // starts the program with no console window of its own; throws std::system_error if Windows
    // can't start it
    static ProcessHandle start(const std::filesystem::path& program, const LaunchOptions& options = {});

    // closes the handle; the process itself keeps running
    ~ProcessHandle();

    // takes the handle, leaving other empty
    ProcessHandle(ProcessHandle&& other) noexcept;

    // closes this handle and takes other's
    ProcessHandle& operator=(ProcessHandle&& other) noexcept;

    ProcessHandle(const ProcessHandle&) = delete;
    ProcessHandle& operator=(const ProcessHandle&) = delete;

    // waits until the process exits or timeout passes; true if it exited
    bool wait_for_exit(std::chrono::milliseconds timeout) const;

    // the process's id
    std::uint32_t id() const;

    // what the process ended with, or nullopt while it runs
    std::optional<std::uint32_t> exit_code() const;

    // the executable it runs, or an empty path if Windows won't say
    std::filesystem::path program_path() const;

    // ends the process at once, losing whatever it hadn't saved; does nothing if it has ended, or
    // was opened with open_to_wait
    void terminate() const;

private:
    // takes ownership of an open handle
    explicit ProcessHandle(void* handle);

    // opaque OS handle, so this header doesn't need <windows.h>
    void* handle_;
};

} // namespace sentiment::platform

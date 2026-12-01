// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace sentiment::platform {

// id the OS gave this process; lets clients check whether the engine in a discovery file is alive
std::uint32_t current_process_id();

// full path of this process's executable; files shipped next to it are found from here
std::filesystem::path executable_path();

// open handle to a process, for waiting until it exits; while the handle is open the OS can't
// give the pid to another process, so open it before asking the process to exit
class ProcessHandle {
public:
    // opens the process with this pid; nullopt if no such process exists or it can't be opened
    static std::optional<ProcessHandle> open(std::uint32_t pid);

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

private:
    // takes ownership of an open handle
    explicit ProcessHandle(void* handle);

    // opaque OS handle, so this header doesn't need <windows.h>
    void* handle_;
};

} // namespace sentiment::platform

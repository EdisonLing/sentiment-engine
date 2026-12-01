// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/process.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace sentiment::platform {

// asks Windows for this process's id
std::uint32_t current_process_id()
{
    return static_cast<std::uint32_t>(::GetCurrentProcessId());
}

// GetModuleFileNameW truncates silently when the buffer is too small, so grow it until the path
// fits; long paths can exceed MAX_PATH
std::filesystem::path executable_path()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            throw std::system_error{static_cast<int>(::GetLastError()), std::system_category(),
                                    "GetModuleFileNameW"};
        }
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

// SYNCHRONIZE is the only right needed to wait on a process
std::optional<ProcessHandle> ProcessHandle::open(std::uint32_t pid)
{
    HANDLE handle = ::OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return std::nullopt;
    }
    return ProcessHandle{handle};
}

// takes ownership of an open handle
ProcessHandle::ProcessHandle(void* handle)
    : handle_{handle}
{
}

// closes the handle; the process itself keeps running
ProcessHandle::~ProcessHandle()
{
    if (handle_ != nullptr) {
        ::CloseHandle(handle_);
    }
}

// takes the handle, leaving other empty
ProcessHandle::ProcessHandle(ProcessHandle&& other) noexcept
    : handle_{std::exchange(other.handle_, nullptr)}
{
}

// closes our handle and takes other's
ProcessHandle& ProcessHandle::operator=(ProcessHandle&& other) noexcept
{
    if (this != &other) {
        if (handle_ != nullptr) {
            ::CloseHandle(handle_);
        }
        handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
}

// a process handle becomes signaled when the process exits
bool ProcessHandle::wait_for_exit(std::chrono::milliseconds timeout) const
{
    // INFINITE is a special value, so cap just below it
    const auto milliseconds = static_cast<DWORD>(
        std::clamp<std::chrono::milliseconds::rep>(timeout.count(), 0, INFINITE - 1));
    const DWORD result = ::WaitForSingleObject(handle_, milliseconds);
    if (result == WAIT_FAILED) {
        throw std::system_error{static_cast<int>(::GetLastError()), std::system_category(),
                                "WaitForSingleObject"};
    }
    return result == WAIT_OBJECT_0;
}

} // namespace sentiment::platform

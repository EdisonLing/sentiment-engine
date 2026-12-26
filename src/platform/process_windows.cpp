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

namespace {

// one argument written so the program reads it back unchanged: quoted, with the backslashes that
// come before a quote doubled, as Windows's command line rules require
std::wstring quoted(const std::wstring& argument)
{
    std::wstring result = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
        } else {
            if (character == L'"') {
                result.append(backslashes + 1, L'\\');
            }
            backslashes = 0;
        }
        result += character;
    }
    result.append(backslashes, L'\\');
    result += L'"';
    return result;
}

// a job that ends its processes when its last handle closes, which Windows does for us when this
// process ends in any way. it is never closed by hand
HANDLE end_with_parent_job()
{
    static const HANDLE job = [] {
        const HANDLE created = ::CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (created != nullptr) {
            ::SetInformationJobObject(created, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        }
        return created;
    }();
    return job;
}

// the error of the last Windows call, naming it
std::system_error last_error(const char* call)
{
    return std::system_error{static_cast<int>(::GetLastError()), std::system_category(), call};
}

} // namespace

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

// the rights to wait on it, ask about it and end it
std::optional<ProcessHandle> ProcessHandle::open(std::uint32_t pid)
{
    HANDLE handle = ::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE,
                                  static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return std::nullopt;
    }
    return ProcessHandle{handle};
}

// the rights to wait on it and ask about it
std::optional<ProcessHandle> ProcessHandle::open_to_wait(std::uint32_t pid)
{
    HANDLE handle = ::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return std::nullopt;
    }
    return ProcessHandle{handle};
}

// started suspended when it must end with us, so it is in the job before it can run or start
// anything itself
ProcessHandle ProcessHandle::start(const std::filesystem::path& program, const LaunchOptions& options)
{
    std::wstring command_line = quoted(program.native());
    for (const std::wstring& argument : options.arguments) {
        command_line += L' ' + quoted(argument);
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const DWORD flags = CREATE_NO_WINDOW | (options.end_with_parent ? CREATE_SUSPENDED : 0);
    if (!::CreateProcessW(program.c_str(), command_line.data(), nullptr, nullptr, FALSE, flags, nullptr,
                          options.working_directory.empty() ? nullptr : options.working_directory.c_str(), &startup,
                          &process)) {
        throw last_error("CreateProcessW");
    }
    ProcessHandle started{process.hProcess};
    if (options.end_with_parent) {
        if (end_with_parent_job() == nullptr || !::AssignProcessToJobObject(end_with_parent_job(), process.hProcess)) {
            const std::system_error error = last_error("AssignProcessToJobObject");
            started.terminate();
            ::CloseHandle(process.hThread);
            throw error;
        }
        ::ResumeThread(process.hThread);
    }
    ::CloseHandle(process.hThread);
    return started;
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

// read from the handle, which stays valid after the process ends
std::uint32_t ProcessHandle::id() const
{
    return static_cast<std::uint32_t>(::GetProcessId(handle_));
}

// the exit code only means something once the handle is signaled
std::optional<std::uint32_t> ProcessHandle::exit_code() const
{
    if (!wait_for_exit(std::chrono::milliseconds{0})) {
        return std::nullopt;
    }
    DWORD code = 0;
    if (!::GetExitCodeProcess(handle_, &code)) {
        throw last_error("GetExitCodeProcess");
    }
    return static_cast<std::uint32_t>(code);
}

// asks for the Windows form of the path
std::filesystem::path ProcessHandle::program_path() const
{
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!::QueryFullProcessImageNameW(handle_, 0, path.data(), &length)) {
        return {};
    }
    path.resize(length);
    return path;
}

// fails harmlessly if the process has already ended
void ProcessHandle::terminate() const
{
    ::TerminateProcess(handle_, 1);
}

} // namespace sentiment::platform

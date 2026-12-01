// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/process.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <chrono>
#include <string>

using sentiment::platform::current_process_id;
using sentiment::platform::ProcessHandle;

TEST(CurrentProcessId, MatchesOsProcessId)
{
    EXPECT_EQ(current_process_id(), ::GetCurrentProcessId());
}

TEST(ProcessHandle, CannotOpenInvalidPid)
{
    // pid 0 is the idle process, which can never be opened
    EXPECT_FALSE(ProcessHandle::open(0));
}

// guards against: reporting a running engine as stopped
// expected: waiting on a process that keeps running times out and returns false
// how: wait briefly on this test process itself
TEST(ProcessHandle, WaitTimesOutWhileProcessRuns)
{
    const auto self = ProcessHandle::open(current_process_id());
    ASSERT_TRUE(self);
    EXPECT_FALSE(self->wait_for_exit(std::chrono::milliseconds{50}));
}

// guards against: sentiment-ctl stop never noticing that the engine exited
// expected: waiting on a process that exits returns true
// how: start a short-lived child process and wait on it
TEST(ProcessHandle, WaitReturnsWhenProcessExits)
{
    std::wstring command_line = L"cmd.exe /c exit 0";
    STARTUPINFOW startup{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION child{};
    ASSERT_TRUE(::CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child));

    const auto handle = ProcessHandle::open(child.dwProcessId);
    ::CloseHandle(child.hThread);
    ::CloseHandle(child.hProcess);
    ASSERT_TRUE(handle);
    EXPECT_TRUE(handle->wait_for_exit(std::chrono::seconds{10}));
}

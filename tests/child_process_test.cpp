// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/process.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>

namespace {

using namespace std::chrono_literals;
using sentiment::platform::LaunchOptions;
using sentiment::platform::ProcessHandle;

// the stand-in program, built next to the tests
std::filesystem::path test_program()
{
    return sentiment::platform::executable_path().parent_path() / "sentiment-test-program.exe";
}

// options that give the stand-in these arguments
LaunchOptions with(std::vector<std::wstring> arguments)
{
    LaunchOptions options;
    options.arguments = std::move(arguments);
    return options;
}

} // namespace

TEST(ChildProcessTest, ReportsWhatTheProgramEndedWith)
{
    const ProcessHandle child = ProcessHandle::start(test_program(), with({L"exit", L"7"}));
    ASSERT_TRUE(child.wait_for_exit(10s));
    EXPECT_EQ(child.exit_code(), std::uint32_t{7});
}

TEST(ChildProcessTest, RunsUntilItIsTerminated)
{
    const ProcessHandle child = ProcessHandle::start(test_program(), with({L"sleep"}));
    EXPECT_FALSE(child.wait_for_exit(200ms));
    EXPECT_FALSE(child.exit_code());
    EXPECT_EQ(child.program_path().filename(), "sentiment-test-program.exe");
    child.terminate();
    EXPECT_TRUE(child.wait_for_exit(10s));
}

// paths with spaces and trailing backslashes are where Windows command lines go wrong
TEST(ChildProcessTest, PassesTheFolderAndArgumentsUnchanged)
{
    const sentiment::test::TempDirectory directory;
    const auto folder = directory.path() / "with space";
    std::filesystem::create_directories(folder);
    const auto report = folder / "report.txt";
    LaunchOptions options = with({L"report", report.native(), L"two words", L"C:\\folder with space\\", L"a\"quote",
                                  L""});
    options.working_directory = folder;
    ASSERT_TRUE(ProcessHandle::start(test_program(), options).wait_for_exit(10s));

    std::wifstream file{report};
    std::wstring line;
    std::getline(file, line);
    EXPECT_TRUE(std::filesystem::equivalent(line, folder));
    for (const wchar_t* expected : {L"two words", L"C:\\folder with space\\", L"a\"quote", L""}) {
        ASSERT_TRUE(std::getline(file, line));
        EXPECT_EQ(line, expected);
    }
}

TEST(ChildProcessTest, ThrowsForAProgramThatIsNotThere)
{
    EXPECT_THROW(ProcessHandle::start("C:\\no\\such\\program.exe"), std::system_error);
}

// guards against: a child that outlives a parent that crashed, when it was meant to end with it
// expected: ending the parent without any clean-up ends the child too
// how: have the stand-in start a copy tied to itself, then terminate the stand-in
TEST(ChildProcessTest, EndsAChildWithItsParentWhenAsked)
{
    const sentiment::test::TempDirectory directory;
    const auto pid_file = directory.path() / "pid.txt";
    const ProcessHandle parent = ProcessHandle::start(test_program(), with({L"spawn", pid_file.native()}));
    std::uint32_t pid = 0;
    for (int i = 0; i < 500 && pid == 0; ++i) {
        std::this_thread::sleep_for(20ms);
        std::ifstream{pid_file} >> pid;
    }
    ASSERT_NE(pid, 0u);
    const auto child = ProcessHandle::open(pid);
    ASSERT_TRUE(child);
    EXPECT_FALSE(child->wait_for_exit(200ms));

    parent.terminate();
    EXPECT_TRUE(child->wait_for_exit(10s));
}

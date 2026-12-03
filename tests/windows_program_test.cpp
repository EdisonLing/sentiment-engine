// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/windows_program.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <thread>

namespace {

using namespace std::chrono_literals;
using sentiment::launcher::WindowsProgram;
using sentiment::launcher::WindowsProgramSettings;
using sentiment::platform::ProcessHandle;

// the stand-in, run with one argument
WindowsProgramSettings stand_in(const wchar_t* argument)
{
    WindowsProgramSettings settings;
    settings.executable = SENTIMENT_TEST_PROGRAM;
    settings.launch.arguments = {argument};
    return settings;
}

// a running copy of the stand-in, ended when the test ends
struct Running {
    Running()
    {
        sentiment::platform::LaunchOptions options;
        options.arguments = {L"sleep"};
        process.emplace(ProcessHandle::start(SENTIMENT_TEST_PROGRAM, options));
    }
    ~Running() { process->terminate(); }
    std::optional<ProcessHandle> process;
};

// waits up to 10 s for the program to end
std::optional<std::uint32_t> ended(WindowsProgram& program)
{
    for (int i = 0; i < 500 && !program.exit_code(); ++i) {
        std::this_thread::sleep_for(20ms);
    }
    return program.exit_code();
}

} // namespace

TEST(WindowsProgramTest, StartsTheProgramAndEndsItWhenThereIsNoWayToAsk)
{
    WindowsProgram program{stand_in(L"sleep")};
    program.start();
    EXPECT_FALSE(program.exit_code());
    program.request_stop();
    EXPECT_TRUE(ended(program));
}

// guards against: ending an engine that couldn't be asked or said no, which would cut off what it
// is recording
// expected: only a program with no way to ask is ended by a stop request
// how: ask a running stand-in through functions that accept, decline and throw
TEST(WindowsProgramTest, NeverEndsAProgramThatCanBeAsked)
{
    for (const int behaviour : {0, 1, 2}) {
        WindowsProgramSettings settings = stand_in(L"sleep");
        settings.ask_to_stop = [behaviour]() -> bool {
            if (behaviour == 2) {
                throw std::runtime_error{"not listening"};
            }
            return behaviour == 0;
        };
        WindowsProgram program{settings};
        program.start();
        EXPECT_EQ(program.request_stop(), behaviour == 0);
        std::this_thread::sleep_for(100ms);
        EXPECT_FALSE(program.exit_code()) << behaviour;
        program.terminate();
        EXPECT_TRUE(ended(program));
    }
}

// guards against: a restarted launcher starting a second engine, which exits at once, and leaving
// the first unmanaged
// expected: a running copy of the same executable is taken over
// how: start the stand-in, give its pid, and check that stopping the program ends that process
TEST(WindowsProgramTest, TakesOverARunningCopy)
{
    const Running other;
    WindowsProgramSettings settings = stand_in(L"sleep");
    settings.running_pid = [&other] { return std::optional<std::uint32_t>{other.process->id()}; };
    WindowsProgram program{settings};
    program.start();
    program.terminate();
    EXPECT_TRUE(other.process->wait_for_exit(10s));
}

// guards against: a stale discovery file whose pid Windows has given to something else, which the
// launcher would then "manage" and kill
// expected: a process running another executable is left alone and a new copy is started
// how: give the pid of this test process
TEST(WindowsProgramTest, IgnoresAPidThatBelongsToAnotherProgram)
{
    WindowsProgramSettings settings = stand_in(L"sleep");
    settings.running_pid = [] { return std::optional{sentiment::platform::current_process_id()}; };
    WindowsProgram program{settings};
    program.start();
    program.terminate();
    EXPECT_TRUE(ended(program));
}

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

TEST(WindowsProgramTest, AsksTheProgramToStopAndEndsItIfAskingFails)
{
    int asked = 0;
    WindowsProgramSettings settings = stand_in(L"sleep");
    settings.ask_to_stop = [&asked] { ++asked; };
    WindowsProgram polite{settings};
    polite.start();
    polite.request_stop();
    EXPECT_EQ(asked, 1);
    EXPECT_FALSE(polite.exit_code());
    polite.terminate();
    EXPECT_TRUE(ended(polite));

    settings.ask_to_stop = [] { throw std::runtime_error{"not listening"}; };
    WindowsProgram deaf{settings};
    deaf.start();
    deaf.request_stop();
    EXPECT_TRUE(ended(deaf));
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

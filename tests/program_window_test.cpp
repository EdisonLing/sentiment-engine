// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/program_window.hpp"

#include "platform/process.hpp"

#include <gtest/gtest.h>

namespace {

using namespace sentiment::platform;

} // namespace

// windows that open, close and change are looked at by TargetCaptureLiveTest, with real ones
TEST(ProgramWindowTest, KnowsNothingOfAWindowThatIsNotThere)
{
    for (const WindowHandle window : {WindowHandle{0}, WindowHandle{0xFFFFFFF1}, ~WindowHandle{0}}) {
        EXPECT_FALSE(window_state(window)) << window;
        EXPECT_EQ(window_owner(window), 0u) << window;
        EXPECT_EQ(monitor_of_window(window), "") << window;
        const WindowNames names = window_names(window);
        EXPECT_EQ(names.title + names.class_name + names.program, "") << window;
    }
}

TEST(ProgramWindowTest, FindsNoWindowOfAProgramWithoutOne)
{
    EXPECT_EQ(main_window_of(0), 0u);
    EXPECT_EQ(main_window_of(current_process_id()), 0u);
}

// guards against: a game's anti-cheat being given a reason to object
// expected: a handle for waiting tells when the process ends, but can't end it
// how: try to end this very process with it, which would end the test
TEST(ProgramWindowTest, AHandleForWaitingCannotEndTheProgram)
{
    const auto process = ProcessHandle::open_to_wait(current_process_id());
    ASSERT_TRUE(process);
    process->terminate();
    EXPECT_FALSE(process->exit_code());
    EXPECT_EQ(process->program_path(), executable_path());
    EXPECT_FALSE(ProcessHandle::open_to_wait(0));
}

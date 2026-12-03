// SPDX-License-Identifier: GPL-2.0-or-later

#include "interactive_desktop.hpp"
#include "platform/hotkey.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using namespace std::chrono_literals;
using sentiment::platform::GlobalHotkey;
using sentiment::platform::Hotkey;
using sentiment::platform::parse_hotkey;

// a combination no program is likely to use: ctrl+alt+shift+f24
const Hotkey kTestHotkey = parse_hotkey("ctrl+alt+shift+f24");

// waits for the condition, polling every 10 ms and giving up after 3 s
template <typename Condition>
bool wait_for(Condition condition)
{
    const auto give_up = std::chrono::steady_clock::now() + 3s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

// presses and releases the test combination the way a keyboard would, through the input queue
void press_test_hotkey()
{
    const WORD keys[] = {VK_CONTROL, VK_MENU, VK_SHIFT, VK_F24};
    INPUT inputs[8] = {};
    for (int i = 0; i < 4; ++i) {
        inputs[i].type = INPUT_KEYBOARD;
        inputs[i].ki.wVk = keys[i];
        inputs[7 - i].type = INPUT_KEYBOARD;
        inputs[7 - i].ki.wVk = keys[i];
        inputs[7 - i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    ASSERT_EQ(::SendInput(8, inputs, sizeof(INPUT)), 8u);
}

// guards against: a hotkey that registers but never reaches the program, fires more than once for
// one press, or keeps firing after it is destroyed
// expected: one press runs the function once, a second press runs it again, and a press after the
// hotkey is gone runs nothing
// how: register the combination, send the real key presses with SendInput, count the calls
TEST(GlobalHotkeyLiveTest, RunsTheFunctionOncePerPressUntilDestroyed)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    std::atomic<int> presses = 0;
    {
        GlobalHotkey hotkey{kTestHotkey, [&] { ++presses; }};
        press_test_hotkey();
        ASSERT_TRUE(wait_for([&] { return presses == 1; }));
        std::this_thread::sleep_for(150ms);
        EXPECT_EQ(presses, 1);

        press_test_hotkey();
        ASSERT_TRUE(wait_for([&] { return presses == 2; }));
    }
    press_test_hotkey();
    std::this_thread::sleep_for(300ms);
    EXPECT_EQ(presses, 2);
}

// guards against: a second registration of a taken combination silently doing nothing, which would
// leave the user pressing a key that does nothing
// expected: the second hotkey refuses with a message about another program using the combination,
// and the first keeps working; once the first is gone the combination can be registered again
// how: register twice, press the keys, destroy the first, register a third
TEST(GlobalHotkeyLiveTest, RefusesACombinationThatIsTakenAndFreesItWhenDestroyed)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    std::atomic<int> presses = 0;
    auto first = std::make_unique<GlobalHotkey>(kTestHotkey, [&] { ++presses; });

    try {
        GlobalHotkey second{kTestHotkey, [] {}};
        FAIL() << "expected the second registration to fail";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string{error.what()}.find("another program"), std::string::npos) << error.what();
    }

    press_test_hotkey();
    ASSERT_TRUE(wait_for([&] { return presses == 1; }));

    first.reset();
    EXPECT_NO_THROW(GlobalHotkey third(kTestHotkey, [] {}));
}

// guards against: a function that throws ending the hotkey's thread, so later presses do nothing
// expected: the next press still runs the function
// how: the function throws on its first call and counts on the second
TEST(GlobalHotkeyLiveTest, KeepsWorkingAfterTheFunctionThrows)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    std::atomic<int> calls = 0;
    GlobalHotkey hotkey{kTestHotkey, [&] {
                            if (++calls == 1) {
                                throw std::runtime_error{"save failed"};
                            }
                        }};
    press_test_hotkey();
    ASSERT_TRUE(wait_for([&] { return calls == 1; }));
    press_test_hotkey();
    ASSERT_TRUE(wait_for([&] { return calls == 2; }));
}

} // namespace

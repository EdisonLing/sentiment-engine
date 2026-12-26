// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/hotkey.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using sentiment::platform::GlobalHotkey;
using sentiment::platform::Hotkey;
using sentiment::platform::parse_hotkey;

// the message of the exception parsing the text throws, or nothing if it parses
std::optional<std::string> parse_error(const std::string& text)
{
    try {
        parse_hotkey(text);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return std::nullopt;
}

TEST(ParseHotkeyTest, ReadsModifiersAndAKey)
{
    EXPECT_EQ(parse_hotkey("ctrl+alt+f10"), (Hotkey{Hotkey::kControl | Hotkey::kAlt, 0x79}));
    EXPECT_EQ(parse_hotkey("shift+a"), (Hotkey{Hotkey::kShift, 'A'}));
    EXPECT_EQ(parse_hotkey("win+7"), (Hotkey{Hotkey::kWindows, '7'}));
    EXPECT_EQ(parse_hotkey("alt+f1"), (Hotkey{Hotkey::kAlt, 0x70}));
    EXPECT_EQ(parse_hotkey("alt+f24"), (Hotkey{Hotkey::kAlt, 0x87}));
    EXPECT_EQ(parse_hotkey("ctrl+pagedown"), (Hotkey{Hotkey::kControl, 0x22}));
    EXPECT_EQ(parse_hotkey("ctrl+shift+alt+win+space"),
              (Hotkey{Hotkey::kControl | Hotkey::kShift | Hotkey::kAlt | Hotkey::kWindows, 0x20}));
}

TEST(ParseHotkeyTest, IgnoresCaseSpacesAndOrder)
{
    EXPECT_EQ(parse_hotkey(" Ctrl + ALT + F10 "), parse_hotkey("ctrl+alt+f10"));
    EXPECT_EQ(parse_hotkey("f10+alt+control"), parse_hotkey("ctrl+alt+f10"));
}

// guards against: a bad hotkey text being accepted and then doing something other than what the
// user meant (a bare letter stealing that key from every program, a typo taken as another key)
// expected: each of these is refused with a message that says what is wrong
// how: parse texts with no modifier, no key, two keys, a repeated modifier, an unknown word, an
// out-of-range function key, and empty parts
TEST(ParseHotkeyTest, RefusesWhatItCantMeanAndSaysWhy)
{
    EXPECT_NE(parse_error("f10")->find("needs a modifier"), std::string::npos);
    EXPECT_NE(parse_error("a")->find("needs a modifier"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+alt")->find("no key"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+a+b")->find("more than one key"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+ctrl+a")->find("twice"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+banana")->find("banana"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+f25")->find("f25"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+f0")->find("f0"), std::string::npos);
    EXPECT_NE(parse_error("")->find("empty part"), std::string::npos);
    EXPECT_NE(parse_error("ctrl+")->find("empty part"), std::string::npos);
    EXPECT_NE(parse_error("+a")->find("empty part"), std::string::npos);
    EXPECT_NE(parse_error("ctrl++a")->find("empty part"), std::string::npos);
}

// this process's raw input registrations
std::vector<RAWINPUTDEVICE> raw_input_devices()
{
    UINT count = 0;
    ::GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE));
    std::vector<RAWINPUTDEVICE> devices(count);
    if (count != 0) {
        ::GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
    }
    return devices;
}

// guards against: the raw input registration being refused, which would only show as a hotkey that
// is dead in some games, or outliving the hotkey, which would keep the keyboard's input coming
// expected: the keyboard is registered for background input while the hotkey exists, and not after
// how: ask Windows for this process's registrations; no key is pressed
TEST(GlobalHotkeyTest, ReadsTheKeyboardInTheBackgroundOnlyWhileItExists)
{
    ASSERT_TRUE(raw_input_devices().empty());
    {
        const GlobalHotkey hotkey{parse_hotkey("ctrl+alt+shift+f23"), [] {}};
        // the constructor returns once the hotkey is registered, just before the keyboard is
        std::vector<RAWINPUTDEVICE> devices;
        for (int i = 0; i < 300 && devices.empty(); ++i) {
            ::Sleep(10);
            devices = raw_input_devices();
        }
        ASSERT_EQ(devices.size(), 1u);
        EXPECT_EQ(devices[0].usUsagePage, 0x01);
        EXPECT_EQ(devices[0].usUsage, 0x06);
        EXPECT_NE(devices[0].dwFlags & RIDEV_INPUTSINK, 0u);
        EXPECT_NE(devices[0].hwndTarget, nullptr);
    }
    EXPECT_TRUE(raw_input_devices().empty());
}

// guards against: the hotkey going dead in some games after its keys are changed, which makes the
// new hotkey before the old one goes
// expected: the keyboard stays registered to the new hotkey's window when the old one is destroyed
// how: overlap two hotkeys and destroy the older; no key is pressed. the keys are this test's own, since
// a combination can be registered only once on the whole PC and tests run side by side
TEST(GlobalHotkeyTest, KeepsReadingTheKeyboardWhenAnOlderOneGoes)
{
    // the window the keyboard's input goes to, once it isn't the given one
    const auto next_window = [](HWND before) {
        for (int i = 0; i < 300; ++i) {
            const std::vector<RAWINPUTDEVICE> devices = raw_input_devices();
            if (!devices.empty() && devices[0].hwndTarget != before) {
                return devices[0].hwndTarget;
            }
            ::Sleep(10);
        }
        return HWND{nullptr};
    };
    std::optional<GlobalHotkey> older{std::in_place, parse_hotkey("ctrl+alt+shift+f21"), [] {}};
    const HWND older_window = next_window(nullptr);
    ASSERT_NE(older_window, nullptr);
    const GlobalHotkey newer{parse_hotkey("ctrl+alt+shift+f22"), [] {}};
    const HWND newer_window = next_window(older_window);
    ASSERT_NE(newer_window, nullptr);

    older.reset();

    const std::vector<RAWINPUTDEVICE> devices = raw_input_devices();
    ASSERT_EQ(devices.size(), 1u);
    EXPECT_EQ(devices[0].hwndTarget, newer_window);
}

} // namespace

// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/hotkey.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <stdexcept>
#include <string>

namespace {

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

} // namespace

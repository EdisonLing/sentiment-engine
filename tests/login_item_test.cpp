// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/login_item.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <string>

namespace {

using sentiment::platform::LoginItem;

// a registry key of the test's own, so the real login items are never touched
class LoginItemTest : public ::testing::Test {
protected:
    // removes the key and what the test put in it
    void TearDown() override { ::RegDeleteTreeW(HKEY_CURRENT_USER, key_.c_str()); }

    const std::wstring key_ = L"Software\\SentimentTest-" + std::to_wstring(::GetCurrentProcessId());
};

} // namespace

TEST_F(LoginItemTest, IsSetAndRemoved)
{
    LoginItem item{L"Sentiment.Test", key_};
    EXPECT_FALSE(item.starts("C:\\a folder\\program.exe"));
    item.enable("C:\\a folder\\program.exe");
    EXPECT_TRUE(item.starts("C:\\a folder\\program.exe"));
    // an entry left by a copy somewhere else is not this one
    EXPECT_FALSE(item.starts("C:\\other\\program.exe"));
    item.disable();
    EXPECT_FALSE(item.starts("C:\\a folder\\program.exe"));
    EXPECT_NO_THROW(item.disable());
}

// Windows splits an unquoted path with spaces and may run the wrong program
TEST_F(LoginItemTest, StoresTheProgramInQuotes)
{
    LoginItem item{L"Sentiment.Test", key_};
    item.enable("C:\\a folder\\program.exe");
    wchar_t value[256]{};
    DWORD bytes = sizeof(value);
    ASSERT_EQ(::RegGetValueW(HKEY_CURRENT_USER, key_.c_str(), L"Sentiment.Test", RRF_RT_REG_SZ, nullptr, value, &bytes),
              ERROR_SUCCESS);
    EXPECT_STREQ(value, L"\"C:\\a folder\\program.exe\"");
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/command_line.hpp"

#include <gtest/gtest.h>

namespace {

using sentiment::launcher::is_quit_request;

// guards against: a quoted or padded --quit being read as a request to start, which would launch
// everything when asked to close it
TEST(LauncherCommandLineTest, ReadsQuitHoweverItIsWritten)
{
    EXPECT_TRUE(is_quit_request(L"launcher.exe --quit"));
    EXPECT_TRUE(is_quit_request(LR"("C:\Program Files\x\launcher.exe" "--quit")"));
    EXPECT_TRUE(is_quit_request(L"launcher.exe   --quit  "));
}

TEST(LauncherCommandLineTest, TakesNothingElseForQuit)
{
    EXPECT_FALSE(is_quit_request(L"launcher.exe"));
    EXPECT_FALSE(is_quit_request(L"launcher.exe --quit now"));
    EXPECT_FALSE(is_quit_request(L"launcher.exe --quitter"));
    EXPECT_FALSE(is_quit_request(L"--quit"));
}

} // namespace

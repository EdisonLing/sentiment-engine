// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/processes.hpp"

#include "platform/process.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace sentiment::platform;

TEST(Processes, ListsThisProcessByItsFileName)
{
    const std::vector<ProcessInfo> processes = list_processes();
    const auto own = std::find_if(processes.begin(), processes.end(),
                                  [](const ProcessInfo& process) { return process.id == current_process_id(); });
    ASSERT_NE(own, processes.end());
    EXPECT_EQ(own->program, executable_path().filename().string());
    EXPECT_NE(own->parent_id, 0u);
}

// the one that started this process was there first, and nothing is known of one that isn't there
TEST(Processes, TellsWhichProcessWasThereFirst)
{
    const std::vector<ProcessInfo> processes = list_processes();
    const auto own = std::find_if(processes.begin(), processes.end(),
                                  [](const ProcessInfo& process) { return process.id == current_process_id(); });
    ASSERT_NE(own, processes.end());
    EXPECT_TRUE(started_before(own->parent_id, own->id));
    EXPECT_FALSE(started_before(own->id, own->parent_id));
    EXPECT_TRUE(started_before(0, own->id));
}

// é and É are one letter to Windows, in UTF-8 as anywhere
TEST(Processes, ComparesNamesWithoutCase)
{
    EXPECT_TRUE(same_program_name("Discord.exe", "discord.EXE"));
    EXPECT_TRUE(same_program_name("Caf\xC3\xA9.exe", "CAF\xC3\x89.exe"));
    EXPECT_TRUE(same_program_name("", ""));
    EXPECT_FALSE(same_program_name("Discord.exe", "DiscordPTB.exe"));
    EXPECT_FALSE(same_program_name("Discord.exe", ""));
}

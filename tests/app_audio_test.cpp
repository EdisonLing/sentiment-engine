// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/app_audio.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

using namespace sentiment::obs;
using sentiment::platform::ProcessInfo;

// guards against: capturing a helper process, which leaves the program's sound out when another
// helper plays it
// expected: the process that wasn't started by one of the same name, wherever it is in the list
// how: a chat program as it runs: started by its updater, with helpers, one of them started by a helper
TEST(AppAudio, TakesTheProcessThatStartedTheOthers)
{
    const std::vector<ProcessInfo> processes{
        {30, 20, "Discord.exe"}, {10, 5, "Update.exe"},  {40, 30, "discord.exe"},
        {20, 10, "Discord.exe"}, {50, 20, "Other.exe"},
    };
    EXPECT_EQ(choose_app_process(processes, "discord.exe"), 20u);
}

TEST(AppAudio, FindsNothingWhileTheProgramIsNotRunning)
{
    EXPECT_EQ(choose_app_process({}, "Discord.exe"), std::nullopt);
    EXPECT_EQ(choose_app_process({{1, 0, "DiscordPTB.exe"}}, "Discord.exe"), std::nullopt);
    EXPECT_EQ(choose_app_process({{1, 0, "Other.exe"}}, "Discord.exe", 1), std::nullopt);
}

// guards against: a track that jumps between two copies of a program, or stays with one that ended
// expected: the captured one is kept while it runs, and then the other one is taken
// how: two copies that know nothing of each other, in both orders
TEST(AppAudio, KeepsToOneOfSeveralCopies)
{
    const ProcessInfo one{10, 1, "game.exe"};
    const ProcessInfo two{20, 1, "game.exe"};
    EXPECT_EQ(choose_app_process({one, two}, "game.exe"), 10u);
    EXPECT_EQ(choose_app_process({one, two}, "game.exe", 20), 20u);
    EXPECT_EQ(choose_app_process({two, one}, "game.exe", 10), 10u);
    EXPECT_EQ(choose_app_process({two}, "game.exe", 10), 20u);
}

// a program whose starter ended, and one that Windows lists as its own starter
TEST(AppAudio, TakesAProcessWithoutAStarter)
{
    EXPECT_EQ(choose_app_process({{10, 999, "a.exe"}}, "a.exe"), 10u);
    EXPECT_EQ(choose_app_process({{10, 10, "a.exe"}}, "a.exe"), 10u);
}

TEST(AppAudio, NamesATrackAfterItsProgram)
{
    EXPECT_EQ(app_track_title("Discord.exe"), "Discord");
    EXPECT_EQ(app_track_title("my.game.EXE"), "my.game");
}

// guards against: tracks for programs next to a mix of everything, which nobody asked for
// expected: none unless desktop audio and microphone are separate, and today's two by default
// how: the same list with and without separate tracks
TEST(AppAudio, HasTracksOnlyBesideSeparateOnes)
{
    EXPECT_TRUE(app_tracks(EncoderSettings{}).empty());
    EncoderSettings settings;
    settings.app_audio_tracks = {"a.exe", "b.exe"};
    EXPECT_EQ(app_tracks(settings), settings.app_audio_tracks);
    settings.separate_audio_tracks = false;
    EXPECT_TRUE(app_tracks(settings).empty());
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/app_audio.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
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

// guards against: a silent track for a program whose sound comes from a helper of a helper, as with
// WebView2, and sound that is in the track twice
// expected: each process of the program is had by exactly one capture, which has a process and those
// it started itself; nothing of other programs is
// how: a program that starts a browser, which starts a helper for its sound, which starts one more
TEST(AppAudio, CapturesEveryProcessOfAProgramOnce)
{
    const std::vector<ProcessInfo> processes{
        {1, 0, "explorer.exe"}, {40, 30, "helper.exe"},  {10, 1, "music.exe"},    {20, 10, "webview.exe"},
        {30, 20, "webview.exe"}, {31, 20, "webview.exe"}, {50, 40, "deepest.exe"}, {2, 1, "other.exe"},
        {3, 2, "webview.exe"},
    };
    const std::vector<std::uint32_t> chosen = choose_app_processes(processes, "music.exe");
    EXPECT_EQ(chosen, (std::vector<std::uint32_t>{10, 30, 31, 50}));
    for (const ProcessInfo& process : processes) {
        const auto captures = std::count_if(chosen.begin(), chosen.end(), [&](std::uint32_t id) {
            return id == process.id || id == process.parent_id;
        });
        EXPECT_EQ(captures, process.id >= 10 ? 1 : 0) << process.id;
    }
}

// the program itself is enough when nothing is deeper than its own helpers, as with Discord
TEST(AppAudio, CapturesOneProcessWhenItsHelpersStartNone)
{
    const std::vector<ProcessInfo> processes{{10, 1, "Discord.exe"}, {20, 10, "Discord.exe"}, {30, 10, "Discord.exe"}};
    EXPECT_EQ(choose_app_processes(processes, "Discord.exe"), std::vector<std::uint32_t>{10});
    EXPECT_TRUE(choose_app_processes(processes, "Other.exe").empty());
}

// the current one comes first in what was chosen, with its helpers after it
TEST(AppAudio, KeepsToOneCopyWithItsHelpers)
{
    const std::vector<ProcessInfo> processes{{10, 1, "a.exe"}, {11, 10, "b.exe"}, {12, 11, "b.exe"},
                                             {20, 1, "a.exe"}, {21, 20, "b.exe"}, {22, 21, "b.exe"}};
    EXPECT_EQ(choose_app_processes(processes, "a.exe"), (std::vector<std::uint32_t>{10, 12}));
    EXPECT_EQ(choose_app_processes(processes, "a.exe", {20, 22}), (std::vector<std::uint32_t>{20, 22}));
}

// guards against: a search that never ends. a process keeps the id of its starter after that ended, and
// Windows may give that id to a process it started later
// expected: each process at most once
// how: two that name each other as their starter, below the program, and one that names itself
TEST(AppAudio, EndsWhenProcessesStartedEachOther)
{
    const std::vector<ProcessInfo> processes{{10, 12, "a.exe"}, {11, 10, "b.exe"}, {12, 11, "c.exe"}, {13, 13, "d.exe"}};
    EXPECT_EQ(choose_app_processes(processes, "a.exe"), (std::vector<std::uint32_t>{10, 12}));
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

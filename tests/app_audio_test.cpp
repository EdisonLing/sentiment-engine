// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/app_audio.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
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

namespace {

using Ids = std::vector<std::uint32_t>;

// the engine's own process in these scenes
constexpr std::uint32_t kEngine = 900;

// a scene with these processes and the engine
SoundScene scene_of(std::vector<ProcessInfo> processes, std::vector<std::string> programs, Ids players = {})
{
    processes.push_back({kEngine, 899, "engine.exe"});
    return {.processes = std::move(processes), .players = std::move(players), .programs = std::move(programs), .own = kEngine};
}

// how many of the captures have the process, given that one has those it started itself too
std::ptrdiff_t times_captured(const Ids& captures, const ProcessInfo& process)
{
    return std::count_if(captures.begin(), captures.end(),
                         [&](std::uint32_t id) { return id == process.id || id == process.parent_id; });
}

} // namespace

// guards against: a silent track for a program whose sound comes from a helper of a helper, as with
// WebView2, and sound that is in the track twice
// expected: each process of the program is had by exactly one capture; nothing of other programs is
// how: a program that starts a browser, which starts a helper for its sound, which starts one more
TEST(AppAudio, CapturesEveryProcessOfAProgramOnce)
{
    const std::vector<ProcessInfo> processes{
        {1, 0, "explorer.exe"}, {40, 30, "helper.exe"},  {10, 1, "music.exe"},    {20, 10, "webview.exe"},
        {30, 20, "webview.exe"}, {31, 20, "webview.exe"}, {50, 40, "deepest.exe"}, {2, 1, "other.exe"},
        {3, 2, "webview.exe"},
    };
    const Ids chosen = plan_sound(scene_of(processes, {"music.exe"})).programs[0];
    EXPECT_EQ(chosen, (Ids{10, 30, 31, 50}));
    for (const ProcessInfo& process : processes) {
        EXPECT_EQ(times_captured(chosen, process), process.id >= 10 ? 1 : 0) << process.id;
    }
}

// the program itself is enough when nothing is deeper than its own helpers, as with Discord
TEST(AppAudio, CapturesOneProcessWhenItsHelpersStartNone)
{
    const SoundPlan plan = plan_sound(scene_of(
        {{10, 1, "Discord.exe"}, {20, 10, "Discord.exe"}, {30, 10, "Discord.exe"}}, {"Discord.exe", "Other.exe"}));
    EXPECT_EQ(plan.programs, (std::vector<Ids>{{10}, {}}));
}

// the one that was found before is kept, with its helpers
TEST(AppAudio, KeepsToOneCopyWithItsHelpers)
{
    SoundScene scene = scene_of({{10, 1, "a.exe"}, {11, 10, "b.exe"}, {12, 11, "b.exe"},
                                 {20, 1, "a.exe"}, {21, 20, "b.exe"}, {22, 21, "b.exe"}}, {"a.exe"});
    const SoundPlan first = plan_sound(scene);
    EXPECT_EQ(first.programs[0], (Ids{10, 12}));
    EXPECT_EQ(first.found[0], 10u);
    scene.found = {20u};
    EXPECT_EQ(plan_sound(scene).programs[0], (Ids{20, 22}));
}

// guards against: a program that is heard in its own track and as an echo in the desktop audio, and one
// that is in neither
// expected: the desktop audio has each player that isn't a chosen program's exactly once
// how: a desktop with two chosen programs, a game, a browser that plays through a helper, and a player
// whose helpers play too, three steps deep
TEST(AppAudio, PutsEverythingElseInTheDesktopAudio)
{
    const std::vector<ProcessInfo> processes{
        {1, 0, "explorer.exe"}, {10, 1, "Discord.exe"}, {11, 10, "Discord.exe"}, {20, 1, "music.exe"},
        {21, 20, "webview.exe"}, {22, 21, "webview.exe"}, {30, 1, "game.exe"},    {40, 1, "browser.exe"},
        {41, 40, "browser.exe"}, {50, 1, "player.exe"},   {51, 50, "part.exe"},   {52, 51, "part.exe"},
        {60, 1, "silent.exe"},
    };
    const Ids others{30, 41, 50, 51, 52};
    Ids players{11, 22};
    players.insert(players.end(), others.begin(), others.end());
    const SoundPlan plan = plan_sound(scene_of(processes, {"Discord.exe", "music.exe"}, players));
    EXPECT_EQ(plan.desktop, (Ids{30, 41, 50, 52}));
    EXPECT_EQ(plan.programs, (std::vector<Ids>{{10}, {20, 22}}));
    for (const ProcessInfo& process : processes) {
        if (std::find(players.begin(), players.end(), process.id) != players.end()) {
            const bool other = std::find(others.begin(), others.end(), process.id) != others.end();
            EXPECT_EQ(times_captured(plan.desktop, process), other ? 1 : 0) << process.id;
        }
    }
}

// guards against: every chosen program in the desktop audio too, because the shell that started them
// played something, and the save sound in a clip
// expected: neither the shell nor what started the engine is captured, but their other programs are
// how: a shell and a launcher that play sound themselves
TEST(AppAudio, LeavesOutTheSoundOfWhatStartedAnotherTracksProgram)
{
    const SoundPlan plan = plan_sound(scene_of({{1, 0, "explorer.exe"}, {10, 1, "Discord.exe"}, {30, 1, "game.exe"},
                                                {899, 1, "launcher.exe"}},
                                               {"Discord.exe"}, {1, 10, 30, 899, kEngine}));
    EXPECT_EQ(plan.desktop, Ids{30});
}

// guards against: a program that was started by another chosen one in the tracks of both
// expected: it is only in its own, and the other keeps the sound of its other helpers
// how: a launcher with a game and a helper, both chosen
TEST(AppAudio, KeepsAProgramOutOfTheTrackOfTheOneThatStartedIt)
{
    const SoundPlan plan = plan_sound(scene_of({{10, 1, "launcher.exe"}, {11, 10, "helper.exe"}, {12, 10, "game.exe"},
                                                {13, 12, "part.exe"}, {14, 13, "part.exe"}},
                                               {"launcher.exe", "game.exe"}, {11, 12}));
    EXPECT_EQ(plan.programs, (std::vector<Ids>{{11}, {12, 14}}));
    EXPECT_TRUE(plan.desktop.empty());
}

// guards against: clips without the game's sound, because the game started a chosen program
// expected: the game is captured, and what it started stays in the desktop audio alone; a copy that
// something else started gets its track as ever
// how: a game that opened a browser, as the target and not
TEST(AppAudio, NeverGivesUpTheSoundOfTheTarget)
{
    SoundScene scene = scene_of({{30, 1, "game.exe"}, {31, 30, "browser.exe"}}, {"browser.exe"}, {30, 31});
    EXPECT_TRUE(plan_sound(scene).desktop.empty());
    scene.target = 30;
    const SoundPlan plan = plan_sound(scene);
    EXPECT_EQ(plan.desktop, Ids{30});
    EXPECT_EQ(plan.programs, std::vector<Ids>{{}});
    scene.processes[1].parent_id = 1;
    EXPECT_EQ(plan_sound(scene).programs, std::vector<Ids>{{31}});
}

// guards against: clips without the game's sound while a monitor is captured, because the game started a
// chosen program, as a click on a link does
// expected: the game is captured as before, and while the browser runs and after it ended. the browser
// has its own track, and its helper, which plays its sound, isn't heard twice
// how: a game that played for a while, with a browser and a voice call it started, then without
TEST(AppAudio, KeepsAGameThatStartedAChosenProgram)
{
    const ProcessInfo helper{32, 31, "browser.exe"};
    SoundScene scene = scene_of({{1, 0, "explorer.exe"}, {30, 1, "game.exe"}, {31, 30, "browser.exe"}, helper,
                                 {40, 30, "voice.exe"}, {50, 1, "player.exe"}},
                                {"browser.exe", "voice.exe"}, {30, 32, 40, 50});
    scene.steady = {30};
    const SoundPlan plan = plan_sound(scene);
    EXPECT_EQ(plan.desktop, (Ids{30, 50}));
    EXPECT_EQ(plan.programs, (std::vector<Ids>{{31}, {40}}));
    EXPECT_EQ(times_captured(plan.desktop, helper), 0);
    std::erase_if(scene.processes, [](const ProcessInfo& process) { return process.id >= 31 && process.id <= 40; });
    EXPECT_EQ(plan_sound(scene).desktop, (Ids{30, 50}));
}

// the same for a game that has a track of its own
TEST(AppAudio, KeepsAChosenGameThatStartedAnotherChosenProgram)
{
    SoundScene scene = scene_of({{30, 1, "game.exe"}, {31, 30, "browser.exe"}, {32, 31, "browser.exe"}},
                                {"game.exe", "browser.exe"}, {30, 32});
    EXPECT_EQ(plan_sound(scene).programs, (std::vector<Ids>{{}, {31}}));
    scene.steady = {30};
    EXPECT_EQ(plan_sound(scene).programs, (std::vector<Ids>{{30}, {31}}));
    EXPECT_TRUE(plan_sound(scene).desktop.empty());
}

// a launcher between them: what it started are all captured apart, and only its own sound is given up
TEST(AppAudio, KeepsAGameWhoseLauncherStartedAChosenProgram)
{
    SoundScene scene = scene_of({{20, 1, "launcher.exe"}, {30, 20, "game.exe"}, {31, 20, "browser.exe"}},
                                {"browser.exe"}, {20, 30, 31});
    scene.steady = {30};
    const SoundPlan plan = plan_sound(scene);
    EXPECT_EQ(plan.desktop, Ids{30});
    EXPECT_EQ(plan.programs, std::vector<Ids>{{31}});
}

// guards against: every chosen program heard twice, and the save sound in a clip
// expected: the shell and what started the engine are left out, however long they played
// how: both of them among the steady ones
TEST(AppAudio, NeverCapturesTheShellOrWhatStartedTheEngine)
{
    SoundScene scene = scene_of({{1, 0, "Explorer.EXE"}, {10, 1, "Discord.exe"}, {30, 1, "game.exe"},
                                 {899, 1, "launcher.exe"}},
                                {"Discord.exe"}, {1, 10, 30, 899, kEngine});
    scene.steady = {1, 30, 899};
    EXPECT_EQ(plan_sound(scene).desktop, Ids{30});
}

// guards against: a launcher taken for a game because of a short sound, and a game that isn't any more
// because it was silent for a moment
// expected: only what played for 2 seconds without a break counts, and then until it ends
// how: a game, short sounds with breaks, and one that only has the device open, looked at 5 times a second
TEST(AppAudio, TellsSteadyPlayersFromShortSounds)
{
    using namespace std::chrono_literals;
    SteadyPlayers steady;
    const auto start = SteadyPlayers::Clock::now();
    for (int i = 0; i < 10; ++i) {
        EXPECT_FALSE(steady.look({{30, true}, {20, i % 5 != 0}, {10, false}, {30, false}}, start + i * 200ms)) << i;
    }
    EXPECT_TRUE(steady.ids().empty());
    EXPECT_TRUE(steady.look({{30, true}, {20, true}}, start + 2s));
    EXPECT_FALSE(steady.look({{30, false}, {20, false}}, start + 2200ms));
    EXPECT_EQ(steady.ids(), Ids{30});
    steady.forget_ended([](std::uint32_t id) { return id != 30; });
    EXPECT_TRUE(steady.ids().empty());
}

// guards against: clips without the sound of a program that the engine started, or seems to have
// started: of the engine's sounds, only its own is unwanted
// expected: the program and its helper are captured, and the engine isn't
// how: the engine and two programs that play, one below the other
TEST(AppAudio, KeepsWhatTheEngineStarted)
{
    const SoundPlan plan = plan_sound(scene_of(
        {{30, kEngine, "game.exe"}, {31, 30, "part.exe"}, {32, 31, "part.exe"}}, {"Discord.exe"}, {30, 32, kEngine}));
    EXPECT_EQ(plan.desktop, (Ids{30, 32}));
}

// a clip has a program that began to play later, and nothing is captured while nobody plays
TEST(AppAudio, AddsAProgramThatStartsToPlay)
{
    SoundScene scene = scene_of({{10, 1, "Discord.exe"}, {30, 1, "game.exe"}}, {"Discord.exe"});
    EXPECT_TRUE(plan_sound(scene).desktop.empty());
    scene.players = {30};
    EXPECT_EQ(plan_sound(scene).desktop, Ids{30});
}

// guards against: clips without the game, because its id was that of the process that started a chosen
// program, or because that of its own starter is another program's now
// expected: the game is captured once the false starters are forgotten, and true ones are kept
// how: a game that is newer than the chosen program it seems to have started, and one that is older than
// the helper it seems to be started by; the ids say in which order they started, but for those two
TEST(AppAudio, ForgetsStartersThatCameLater)
{
    const auto started_before = [](std::uint32_t first, std::uint32_t second) {
        const auto time = [](std::uint32_t id) { return id == 30 ? 500u : id == 31 ? 5u : id; };
        return time(first) <= time(second);
    };
    SoundScene scene = scene_of({{10, 30, "Discord.exe"}, {11, 10, "helper.exe"}, {12, 11, "helper.exe"},
                                 {30, 1, "game.exe"}, {31, 12, "older.exe"}, {40, 777, "alone.exe"}},
                                {"Discord.exe"}, {12, 30, 31, 40});
    EXPECT_EQ(plan_sound(scene).desktop, Ids{40});
    forget_false_starters(scene, started_before);
    const SoundPlan plan = plan_sound(scene);
    EXPECT_EQ(plan.desktop, (Ids{30, 31, 40}));
    EXPECT_EQ(plan.programs, std::vector<Ids>{(Ids{10, 12})});
}

// two that name each other as their starter, with nothing known of when they started
TEST(AppAudio, ForgetsNothingItCannotTell)
{
    SoundScene scene = scene_of({{20, 21, "e.exe"}, {21, 20, "e.exe"}}, {"a.exe"}, {20, 21});
    const std::vector<ProcessInfo> before = scene.processes;
    forget_false_starters(scene, [](std::uint32_t, std::uint32_t) { return true; });
    EXPECT_EQ(scene.processes, before);
}

// guards against: a search that never ends. a process keeps the id of its starter after that ended, and
// Windows may give that id to a process it started later
// expected: each process at most once
// how: two that name each other as their starter, below the program and beside it, and one that names itself
TEST(AppAudio, EndsWhenProcessesStartedEachOther)
{
    const std::vector<ProcessInfo> processes{{10, 12, "a.exe"}, {11, 10, "b.exe"}, {12, 11, "c.exe"},
                                             {13, 13, "d.exe"}, {20, 21, "e.exe"}, {21, 20, "e.exe"}};
    const SoundPlan plan = plan_sound(scene_of(processes, {"a.exe"}, {13, 20, 21}));
    EXPECT_EQ(plan.programs[0], (Ids{10, 12}));
    EXPECT_EQ(plan.desktop, (Ids{13, 20}));
}

// guards against: readers of a file that take a program's track for a copy of what the first one has
// expected: another name for the first track, but only beside tracks for programs
// how: the settings with and without programs, and with one track
TEST(AppAudio, NamesTheDesktopTrackByWhatIsInIt)
{
    EncoderSettings settings;
    EXPECT_STREQ(desktop_track_title(settings), "Desktop audio");
    settings.app_audio_tracks = {"a.exe"};
    EXPECT_STREQ(desktop_track_title(settings), "Other desktop audio");
    settings.separate_audio_tracks = false;
    EXPECT_STREQ(desktop_track_title(settings), "Desktop audio");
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

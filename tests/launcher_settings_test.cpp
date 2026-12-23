// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_settings.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using sentiment::launcher::LauncherSettings;
using sentiment::launcher::load_clip_directory;
using sentiment::launcher::load_launcher_settings;
using sentiment::launcher::overlay_arguments;
using sentiment::launcher::refresh_launcher_settings;
using sentiment::launcher::save_launcher_settings;

TEST(LauncherSettingsTest, KeepsWhatWasSaved)
{
    const sentiment::test::TempDirectory directory;
    const auto file = directory.path() / "new folder" / "launcher.json";
    EXPECT_EQ(load_launcher_settings(file), LauncherSettings{});
    save_launcher_settings(file, {.border_animation = true});
    EXPECT_TRUE(load_launcher_settings(file).border_animation);
    save_launcher_settings(file, {.overlay_in_recordings = true});
    EXPECT_FALSE(load_launcher_settings(file).border_animation);
    EXPECT_TRUE(load_launcher_settings(file).overlay_in_recordings);
    save_launcher_settings(file, {.overlay_corner = "bottom-right", .overlay_quiet = true});
    EXPECT_EQ(load_launcher_settings(file), (LauncherSettings{.overlay_corner = "bottom-right", .overlay_quiet = true}));
    save_launcher_settings(file, {});
    EXPECT_EQ(load_launcher_settings(file), LauncherSettings{});
}

// guards against: a damaged file keeping the launcher from starting, or switching the animation on
// expected: anything that isn't the setting reads as off
// how: write text that isn't json, json of the wrong shape and an unknown value
TEST(LauncherSettingsTest, ReadsAFileItCantUseAsTheDefaults)
{
    const sentiment::test::TempDirectory directory;
    const auto file = directory.path() / "launcher.json";
    for (const char* text : {"", "not json", "[1]", R"({"start_animation": 3})", R"({"start_animation": "x"})", R"({"overlay_in_recordings": "yes"})",
                             R"({"overlay_corner": "middle"})", R"({"overlay_corner": 1})", R"({"overlay_quiet": "yes"})"}) {
        std::ofstream{file, std::ios::binary} << text;
        EXPECT_EQ(load_launcher_settings(file), LauncherSettings{}) << text;
    }
}

// guards against: another program's change waiting for the next start or being undone by the next tray
// choice, and the launcher's own saves restarting the overlay
// expected: a file with other settings is taken over once; one with the same settings, or an
// unchanged one, reports nothing
// how: save as another program would, refresh twice, then save a choice of our own on top and refresh
TEST(LauncherSettingsTest, TakesOverWhatAnotherProgramSaved)
{
    const sentiment::test::TempDirectory directory;
    const auto file = directory.path() / "launcher.json";
    LauncherSettings own{.border_animation = true};
    std::filesystem::file_time_type seen{};
    EXPECT_FALSE(refresh_launcher_settings(file, own, seen));
    EXPECT_TRUE(own.border_animation);

    save_launcher_settings(file, {.border_animation = true, .overlay_corner = "top-right"});
    EXPECT_TRUE(refresh_launcher_settings(file, own, seen));
    EXPECT_EQ(own, (LauncherSettings{.border_animation = true, .overlay_corner = "top-right"}));
    EXPECT_FALSE(refresh_launcher_settings(file, own, seen));

    own.overlay_quiet = true;
    // not saved yet, so the unchanged file must not take the choice back
    EXPECT_FALSE(refresh_launcher_settings(file, own, seen));
    EXPECT_TRUE(own.overlay_quiet);
    save_launcher_settings(file, own);
    EXPECT_FALSE(refresh_launcher_settings(file, own, seen));
    EXPECT_EQ(load_launcher_settings(file), own);
    EXPECT_EQ(own.overlay_corner, "top-right");
}

// guards against: a file caught half written or damaged by hand resetting a running overlay, or
// never being looked at again
// expected: nothing changes until the file can be used, which then counts even at the same time
// how: refresh from a broken file, then repair it and put its old time back
TEST(LauncherSettingsTest, KeepsTheSettingsWhileTheFileCantBeUsed)
{
    const sentiment::test::TempDirectory directory;
    const auto file = directory.path() / "launcher.json";
    LauncherSettings own{.overlay_corner = "bottom-left"};
    std::filesystem::file_time_type seen{};
    std::ofstream{file, std::ios::binary} << "{ not json";
    const auto broken = std::filesystem::last_write_time(file);
    EXPECT_FALSE(refresh_launcher_settings(file, own, seen));
    EXPECT_EQ(own.overlay_corner, "bottom-left");

    std::ofstream{file, std::ios::binary} << R"({"overlay_corner": "top-right"})";
    std::filesystem::last_write_time(file, broken);
    EXPECT_TRUE(refresh_launcher_settings(file, own, seen));
    EXPECT_EQ(own.overlay_corner, "top-right");
}

// guards against: opening another folder than the one the engine saves to
// expected: the folder in the engine's settings file, letters outside ASCII included; the engine's
// default when there is no file or no such key
// how: read a missing file, one without the key and one that names a folder
TEST(LauncherSettingsTest, FindsTheFolderTheEngineSavesClipsIn)
{
    const sentiment::test::TempDirectory directory;
    const auto file = directory.path() / "engine.json";
    const std::filesystem::path videos{L"C:\\Videos"};
    EXPECT_EQ(load_clip_directory(file, videos), videos / "Sentiment" / "Clips");
    std::ofstream{file, std::ios::binary} << R"({"fps": 60})";
    EXPECT_EQ(load_clip_directory(file, videos), videos / "Sentiment" / "Clips");
    std::ofstream{file, std::ios::binary} << "{\"clip_directory\": \"D:\\\\Cl\xC3\xADps\"}";
    EXPECT_EQ(load_clip_directory(file, videos), std::filesystem::path{L"D:\\Cl\u00EDps"});
}

// guards against: a settings file with a mistake in it quietly opening the default folder
// expected: an error, for everything the engine would refuse too
// how: write text that isn't json, json of the wrong shape and folders that aren't absolute
TEST(LauncherSettingsTest, RefusesAClipFolderTheEngineWouldRefuse)
{
    const sentiment::test::TempDirectory directory;
    const auto file = directory.path() / "engine.json";
    for (const char* text : {"", "not json", "[1]", R"({"clip_directory": 3})", R"({"clip_directory": ""})",
                             R"({"clip_directory": "Clips"})"}) {
        std::ofstream{file, std::ios::binary} << text;
        EXPECT_THROW(load_clip_directory(file, L"C:\\Videos"), std::runtime_error) << text;
    }
}

// guards against: a choice that is saved but never reaches the overlay, or an argument it refuses,
// which would keep it from starting
// expected: the overlay's documented options, with only the corner while everything is at its default
// how: compare the arguments for the defaults and for everything changed
TEST(LauncherSettingsTest, GivesTheOverlayEverySetting)
{
    EXPECT_EQ(overlay_arguments({}), (std::vector<std::wstring>{L"--corner", L"top-left"}));
    EXPECT_EQ(overlay_arguments({.border_animation = true,
                                 .overlay_in_recordings = true,
                                 .overlay_corner = "bottom-left",
                                 .overlay_quiet = true}),
              (std::vector<std::wstring>{L"--corner", L"bottom-left", L"--quiet", L"--start-animation", L"border",
                                         L"--capturable"}));
}

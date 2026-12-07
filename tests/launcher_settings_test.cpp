// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_settings.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <fstream>

using sentiment::launcher::LauncherSettings;
using sentiment::launcher::load_launcher_settings;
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
    for (const char* text : {"", "not json", "[1]", R"({"start_animation": 3})", R"({"start_animation": "x"})", R"({"overlay_in_recordings": "yes"})"}) {
        std::ofstream{file, std::ios::binary} << text;
        EXPECT_EQ(load_launcher_settings(file), LauncherSettings{}) << text;
    }
}

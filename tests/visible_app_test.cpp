// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/visible_app.hpp"

#include "platform/monitors.hpp"
#include "platform/process.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <string>

namespace {

using sentiment::platform::program_display_name;
using sentiment::platform::visible_app_name;

} // namespace

// guards against: clips named after a file nobody knows ("cmd"), or not named at all because the
// program has no description
// expected: a Windows program gives its description, and one without a version resource (this test)
// or that isn't there gives its file name
// how: ask for each; the description's words depend on the language, so only that it isn't the
// file name is checked
TEST(VisibleAppTest, NamesAProgramByItsDescriptionOrElseItsFile)
{
    wchar_t folder[MAX_PATH];
    ASSERT_NE(::GetSystemDirectoryW(folder, MAX_PATH), 0u);
    const std::string described = program_display_name(std::filesystem::path{folder} / L"cmd.exe");
    EXPECT_FALSE(described.empty());
    EXPECT_NE(described, "cmd");

    EXPECT_EQ(program_display_name(sentiment::platform::executable_path()), "sentiment-platform-tests");
    EXPECT_EQ(program_display_name(L"C:\\nowhere\\Some Game.exe"), "Some Game");
}

// guards against: clips called "LockApp.exe", as some programs give their file name as description
// expected: the name without the extension
// how: ask for Windows's lock screen, which does that; skipped where it isn't installed
TEST(VisibleAppTest, DropsTheExtensionFromADescriptionThatIsTheFileName)
{
    wchar_t folder[MAX_PATH];
    ASSERT_NE(::GetWindowsDirectoryW(folder, MAX_PATH), 0u);
    const std::filesystem::path program =
        std::filesystem::path{folder} / L"SystemApps" / L"Microsoft.LockApp_cw5n1h2txyewy" / L"LockApp.exe";
    if (!std::filesystem::exists(program)) {
        GTEST_SKIP() << "no lock screen program here";
    }
    EXPECT_EQ(program_display_name(program), "LockApp");
}

// guards against: a save delayed by looking for the app, since the look happens on the way to it
// expected: every monitor, and an id that isn't there, get an answer in well under a frame of a
// person noticing. which app it is depends on the desktop, so it is only checked not to be ours
// how: ask for each and take the time; the limit is generous because test machines are busy
TEST(VisibleAppTest, AnswersQuicklyForAnyMonitorAndNeverNamesUs)
{
    std::vector<std::string> ids{"", "no such monitor"};
    for (const auto& monitor : sentiment::platform::list_monitors()) {
        ids.push_back(monitor.id);
    }
    for (const std::string& id : ids) {
        const auto asked = std::chrono::steady_clock::now();
        const std::string name = visible_app_name(id);
        const auto taken = std::chrono::steady_clock::now() - asked;
        EXPECT_LT(taken, std::chrono::milliseconds{500}) << id;
        EXPECT_EQ(name.find("entiment"), std::string::npos) << name;
        RecordProperty("milliseconds", static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(taken).count()));
    }
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/clip_name.hpp"

#include <gtest/gtest.h>

#include <string>

namespace {

using sentiment::obs::clip_name_format;

const std::string kTime = "__%CCYY-%MM-%DD__%hh-%mm-%ss";

} // namespace

TEST(ClipNameTest, PutsTheAppBeforeTheTimeWithHyphensForSpaces)
{
    EXPECT_EQ(clip_name_format("Elden Ring"), "Elden-Ring" + kTime);
    EXPECT_EQ(clip_name_format("Counter-Strike 2"), "Counter-Strike-2" + kTime);
    EXPECT_EQ(clip_name_format("Pok\xC3\xA9mon"), "Pok\xC3\xA9mon" + kTime);
}

// guards against: an app's name that makes the clip impossible to write, lands it in another
// folder, is filled in by libobs as if it were part of the time, or holds a "__", so the name can't
// be split into its parts again
// expected: what a file name, libobs or the pattern can't take becomes one hyphen, at the ends
// nothing, and trademark signs go
// how: names with each of those characters
TEST(ClipNameTest, LeavesOutWhatAFileNameOrThePatternCannotHold)
{
    EXPECT_EQ(clip_name_format("..\\..\\a/b:c*d?e\"f<g>h|i"), "..-..-a-b-c-d-e-f-g-h-i" + kTime);
    EXPECT_EQ(clip_name_format("100% Orange %hh"), "100-Orange-hh" + kTime);
    EXPECT_EQ(clip_name_format("my__game _ two"), "my-game-two" + kTime);
    EXPECT_EQ(clip_name_format("  League of Legends (TM) Client. "), "League-of-Legends-Client" + kTime);
    EXPECT_EQ(clip_name_format("ELDEN RING\xE2\x84\xA2"), "ELDEN-RING" + kTime);
    EXPECT_EQ(clip_name_format("tab\there\n"), "tab-here" + kTime);
}

TEST(ClipNameTest, CallsAClipOfNoAppDesktop)
{
    EXPECT_EQ(clip_name_format(""), "Desktop" + kTime);
    EXPECT_EQ(clip_name_format(" ?_\xC2\xAE "), "Desktop" + kTime);
}

// half a character would make the name invalid text, and libobs couldn't create the file
TEST(ClipNameTest, CutsALongNameBetweenCharacters)
{
    std::string name = "a";
    for (int i = 0; i < 100; ++i) {
        name += "\xC3\xA9";
    }
    EXPECT_EQ(clip_name_format(name), name.substr(0, 79) + kTime);
}

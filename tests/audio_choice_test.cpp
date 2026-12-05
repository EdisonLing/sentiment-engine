// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/audio_choice.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using sentiment::obs::AudioChoice;
using sentiment::obs::choose_audio_device;

TEST(AudioChoiceTest, TakesTheChosenDeviceTheDefaultOrNone)
{
    const std::vector<std::string> ids{"a", "b"};
    EXPECT_EQ(choose_audio_device(ids, "b"), AudioChoice{"b"});
    EXPECT_EQ(choose_audio_device(ids, "default"), AudioChoice{"default"});
    EXPECT_EQ(choose_audio_device(ids, ""), AudioChoice{""});
    EXPECT_EQ(choose_audio_device({}, "default"), AudioChoice{"default"});
}

// guards against: silence in every clip because the saved device was unplugged
// expected: Windows's default stands in, and is said to
// how: ask for an id that isn't listed
TEST(AudioChoiceTest, TakesTheDefaultWhenTheChosenDeviceIsGone)
{
    EXPECT_EQ(choose_audio_device({"a"}, "gone"), (AudioChoice{"default", true}));
}

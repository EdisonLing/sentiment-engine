// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/audio_devices.hpp"

#include <gtest/gtest.h>

#include <set>
#include <string>

using sentiment::platform::AudioDirection;

// holds on any machine; one with no audio device of a direction has nothing to check for it
TEST(AudioDevicesTest, ListsEachDeviceOnceWithAtMostOneDefault)
{
    for (const AudioDirection direction : {AudioDirection::output, AudioDirection::input}) {
        std::set<std::string> ids;
        int defaults = 0;
        for (const auto& device : sentiment::platform::list_audio_devices(direction)) {
            EXPECT_FALSE(device.id.empty());
            EXPECT_TRUE(ids.insert(device.id).second) << device.id;
            EXPECT_FALSE(device.name.empty()) << device.id;
            defaults += device.is_default ? 1 : 0;
        }
        EXPECT_LE(defaults, 1);
    }
}

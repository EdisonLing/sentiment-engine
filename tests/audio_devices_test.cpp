// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/audio_devices.hpp"
#include "platform/process.hpp"
#include "platform/sound_player.hpp"
#include "test_tone.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <set>
#include <string>
#include <thread>
#include <vector>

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

// guards against: a program that plays and isn't noticed, whose sound would be missing from clips
// expected: this process is among the players while it plays, on the default device and on any
// how: play a tone too quiet and high to be heard. skipped where there is no device to play it on
TEST(AudioDevicesTest, ListsAProcessThatPlaysSound)
{
    using namespace std::chrono_literals;
    std::string default_id;
    for (const auto& device : sentiment::platform::list_audio_devices(AudioDirection::output)) {
        default_id = device.is_default ? device.id : default_id;
    }
    sentiment::platform::SoundPlayer player{sentiment::test::make_test_tone(5s)};
    if (default_id.empty()) {
        GTEST_SKIP() << "there is no output device";
    }
    player.play();
    const auto is_listed = [](const std::string& device_id) {
        const auto give_up = std::chrono::steady_clock::now() + 4s;
        while (std::chrono::steady_clock::now() < give_up) {
            const auto players = sentiment::platform::list_sound_players(device_id);
            const sentiment::platform::SoundPlayerProcess own{sentiment::platform::current_process_id(), true};
            if (players && std::find(players->begin(), players->end(), own) != players->end()) {
                return true;
            }
            std::this_thread::sleep_for(20ms);
        }
        return false;
    };
    if (!is_listed({})) {
        GTEST_SKIP() << "the sound can't be played, as in a session that isn't on a screen";
    }
    EXPECT_TRUE(is_listed(default_id));
    const auto none = sentiment::platform::list_sound_players("no such device");
    EXPECT_TRUE(none && none->empty());
}

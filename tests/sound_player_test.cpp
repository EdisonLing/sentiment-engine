// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/sound_player.hpp"

#include "test_tone.hpp"

#include <gtest/gtest.h>

#include <chrono>

using namespace std::chrono_literals;

// guards against: a sound that holds up the engine's events until it has ended, or that keeps
// playing from freed memory after the player is gone
// expected: starting it, starting it over and destroying the player all take far less than its length
// how: a 10 s tone that can't be heard. that it is played at all is checked where it can be measured
// (CaptureSourcesTest.LeavesOutTheSoundOfTheEngineItself)
TEST(SoundPlayerTest, NeverWaitsForTheSoundToEnd)
{
    const auto start = std::chrono::steady_clock::now();
    {
        sentiment::platform::SoundPlayer player{sentiment::test::make_test_tone(10s)};
        player.play();
        player.play();
    }
    EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
}

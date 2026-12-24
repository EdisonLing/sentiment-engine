// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/clip_sound_listener.hpp"

#include "core/engine_error.hpp"
#include "fake_engine.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using sentiment::app::ClipSoundListener;
using sentiment::app::make_save_sound;
using sentiment::core::SaveSound;

// the number stored at the offset of a WAV file
template <typename Number>
Number read(const std::vector<std::byte>& wav, std::size_t offset)
{
    Number value{};
    std::memcpy(&value, wav.data() + offset, sizeof(value));
    return value;
}

// how often the sound plays for a clip saved while this desktop audio is captured, with the device
// "speakers" as Windows's default and "headset" next to it
int plays_while_capturing(const std::string& desktop_audio)
{
    sentiment::test::FakeEngine engine;
    engine.engine_status.desktop_audio = desktop_audio;
    engine.audio_list = {{"speakers", "Speakers", true, false}, {"headset", "Headset", false, false}};
    int plays = 0;
    ClipSoundListener listener{engine, [&plays] { ++plays; }};
    listener.on_clip_saved({});
    return plays;
}

} // namespace

TEST(ClipSoundListenerTest, PlaysOncePerSavedClipAndForNothingElse)
{
    sentiment::test::FakeEngine engine;
    engine.engine_status.desktop_audio = "default";
    int plays = 0;
    ClipSoundListener listener{engine, [&plays] { ++plays; }};
    listener.on_clip_save_started();
    listener.on_clip_save_failed(sentiment::core::SaveFailure::write_failed);
    listener.on_recording_stopped({}, sentiment::core::StopReason::requested);
    listener.on_buffer_stopped(sentiment::core::StopReason::requested);
    EXPECT_EQ(plays, 0);
    listener.on_clip_saved({});
    listener.on_clip_saved({});
    EXPECT_EQ(plays, 2);
}

// guards against: the sound being recorded into the next clip
// expected: it plays when nothing or the default is captured (the capture then leaves it out) and
// when another device than the one it plays on is, and not when that very device was chosen
// how: save a clip with each of them captured
TEST(ClipSoundListenerTest, StaysSilentWhenTheSoundWouldBeRecorded)
{
    EXPECT_EQ(plays_while_capturing("default"), 1);
    EXPECT_EQ(plays_while_capturing(""), 1);
    EXPECT_EQ(plays_while_capturing("headset"), 1);
    EXPECT_EQ(plays_while_capturing("speakers"), 0);
}

// guards against: a file Windows can't play, or a sound that is too loud, too long or cut off
// expected: each sound is a well-formed WAV under a second and a half, a quarter of full volume at
// its loudest, that ends in silence, and off has none
// how: read the header and the samples back
TEST(ClipSoundListenerTest, MakesShortQuietSounds)
{
    for (const SaveSound sound : {SaveSound::chime, SaveSound::pop, SaveSound::bell, SaveSound::shutter}) {
        const std::vector<std::byte> wav = make_save_sound(sound);
        ASSERT_GT(wav.size(), 44u);
        EXPECT_EQ(std::memcmp(wav.data(), "RIFF", 4), 0);
        EXPECT_EQ(read<std::uint32_t>(wav, 4), wav.size() - 8);
        EXPECT_EQ(std::memcmp(wav.data() + 8, "WAVEfmt ", 8), 0);
        EXPECT_EQ(read<std::uint32_t>(wav, 24), 48000u);
        EXPECT_EQ(read<std::uint32_t>(wav, 40), wav.size() - 44);
        EXPECT_LT(wav.size() - 44, 48000u * 2 * 3 / 2);

        int loudest = 0;
        for (std::size_t at = 44; at < wav.size(); at += 2) {
            loudest = std::max(loudest, std::abs(int{read<std::int16_t>(wav, at)}));
        }
        EXPECT_NEAR(loudest, 32767 / 4, 2);
        EXPECT_LT(std::abs(int{read<std::int16_t>(wav, wav.size() - 2)}), 30);
    }
    EXPECT_THROW(make_save_sound(SaveSound::off), std::invalid_argument);
}

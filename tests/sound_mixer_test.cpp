// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/sound_mixer.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using sentiment::obs::SoundMixer;

namespace {

// the mixer's sound here has 1000 frames a second, so a frame lasts 1 ms, a packet 10, and pieces of
// the sum have 10 frames
constexpr std::uint64_t kFrame = 10'000;
constexpr std::uint64_t kPacket = 10 * kFrame;

// when the packets start: after more than a year, as large times must not overflow
constexpr std::uint64_t kStart = 400'000'000'000'000;

// a mixer of one channel whose sum is kept as one row of samples from kStart on
class SoundMixerTest : public testing::Test {
protected:
    // a packet of an input, with the same value in all its samples
    void add(std::size_t input, std::uint64_t time, float value, std::size_t frames = 10)
    {
        const std::vector<float> samples(frames, value);
        mixer_.add(input, {time, frames, samples.data()});
    }

    // a packet in which nothing is heard
    void add_silence(std::size_t input, std::uint64_t time) { mixer_.add(input, {time, 10, nullptr}); }

    // what was handed over for these frames, all with one value; -1 if they differ
    float value(std::size_t from, std::size_t to) const
    {
        for (std::size_t i = from; i < to; ++i) {
            if (i >= heard_.size() || heard_[i] != heard_[from]) {
                return -1;
            }
        }
        return heard_[from];
    }

    // puts a piece where its time says, and checks that none overlaps another
    void keep(const SoundMixer::Packet& sum)
    {
        ++pieces_;
        times_.push_back(sum.time);
        const std::size_t at = static_cast<std::size_t>((sum.time - kStart + kFrame / 2) / kFrame);
        EXPECT_GE(at, heard_.size()) << "handed over twice, or out of order";
        heard_.resize(at);
        heard_.insert(heard_.end(), sum.samples, sum.samples + sum.frames);
    }

    int pieces_ = 0;
    std::vector<std::uint64_t> times_;
    std::vector<float> heard_;
    SoundMixer mixer_{1, 1000, [this](const SoundMixer::Packet& sum) { keep(sum); }};
};

} // namespace

// guards against: the sound of a program with one capture held back or moved in time
// expected: every packet comes out at once with its own time, also after a gap, and no silence
// how: one input, with a packet at an odd time, a silent one and a gap
TEST_F(SoundMixerTest, PassesThePacketsOfALoneCaptureAsTheyAre)
{
    const std::size_t input = mixer_.add_input();
    add(input, kStart + 123, 1);
    EXPECT_EQ(times_, (std::vector{kStart + 123}));
    add_silence(input, kStart + 123 + kPacket);
    add(input, kStart + 456 + 40 * kPacket, 2);
    EXPECT_EQ(times_, (std::vector{kStart + 123, kStart + 456 + 40 * kPacket}));
}

// guards against: helpers of a program that play at once coming out one after the other, or one on top
// of the other at the wrong moment. Windows starts each capture's packets when it is opened, so they
// begin at other moments
// expected: the samples of each moment added up, without a gap or a jump, in whole pieces
// how: two inputs whose packets start 4 frames apart
TEST_F(SoundMixerTest, AddsPacketsThatStartAtOtherMoments)
{
    const std::size_t one = mixer_.add_input();
    const std::size_t two = mixer_.add_input();
    for (std::uint64_t i = 0; i < 10; ++i) {
        add(one, kStart + i * kPacket, 1);
        add(two, kStart + 4 * kFrame + i * kPacket, 0.5F);
    }
    ASSERT_EQ(heard_.size(), 100u);
    EXPECT_EQ(pieces_, 10);
    EXPECT_EQ(value(0, 4), 1);
    EXPECT_EQ(value(4, 100), 1.5F);
}

// guards against: a silent helper that holds the sound back, or silence that is handed over
// expected: a silent packet counts as given, and a piece in which nobody is heard isn't handed over
// how: one input that is heard and one that isn't, then two that aren't
TEST_F(SoundMixerTest, CountsSilenceWithoutHandingItOver)
{
    const std::size_t one = mixer_.add_input();
    const std::size_t two = mixer_.add_input();
    add_silence(two, kStart);
    add(one, kStart, 1);
    EXPECT_EQ(pieces_, 1);
    add_silence(one, kStart + kPacket);
    add_silence(two, kStart + kPacket);
    EXPECT_EQ(pieces_, 1);
    add(one, kStart + 2 * kPacket, 2);
    add_silence(two, kStart + 2 * kPacket);
    EXPECT_EQ(pieces_, 2);
    EXPECT_EQ(value(20, 30), 2);
}

// guards against: the whole track going silent, or growing in memory, because one capture stopped
// giving packets
// expected: the others wait 50 ms for it, and of what it gives afterwards only that for moments that
// weren't handed over is added
// how: two inputs of which only one gives packets, and then late ones of the other
TEST_F(SoundMixerTest, WaitsOnlySoLongForACaptureThatLags)
{
    const std::size_t one = mixer_.add_input();
    const std::size_t two = mixer_.add_input();
    for (std::uint64_t i = 0; i < 5; ++i) {
        add(one, kStart + i * kPacket, 1);
    }
    EXPECT_EQ(pieces_, 0);
    add(one, kStart + 5 * kPacket, 1);
    EXPECT_EQ(pieces_, 1);
    // half of the first one is over
    add(two, kStart + 5 * kFrame, 1);
    add(two, kStart + 5 * kFrame + kPacket, 1);
    ASSERT_EQ(heard_.size(), 20u);
    EXPECT_EQ(value(0, 10), 1);
    EXPECT_EQ(value(10, 20), 2);
}

// guards against: sound that waits for a helper that ended, or that is lost with it
// expected: what waited comes out at once, and the capture that is left goes on alone
// how: remove the input that is waited for
TEST_F(SoundMixerTest, ForgetsACaptureThatEnded)
{
    const std::size_t one = mixer_.add_input();
    const std::size_t two = mixer_.add_input();
    add(two, kStart, 1);
    add(one, kStart, 1);
    add(one, kStart + kPacket, 1);
    mixer_.remove_input(two);
    EXPECT_EQ(heard_.size(), 20u);
    add(one, kStart + 2 * kPacket, 1);
    ASSERT_EQ(heard_.size(), 30u);
    EXPECT_EQ(value(0, 10), 2);
    EXPECT_EQ(value(10, 30), 1);
}

// guards against: a gap or a jump in what is captured already when another helper starts
// expected: the first goes on without a break, and the second is added from its first packet on
// how: a second input after a few packets of the first
TEST_F(SoundMixerTest, AddsACaptureThatStartsLater)
{
    const std::size_t one = mixer_.add_input();
    add(one, kStart, 1);
    add(one, kStart + kPacket, 1);
    const std::size_t two = mixer_.add_input();
    for (std::uint64_t i = 2; i < 6; ++i) {
        add(one, kStart + i * kPacket, 1);
        add(two, kStart + 7 * kFrame + i * kPacket, 1);
    }
    ASSERT_EQ(heard_.size(), 60u);
    EXPECT_EQ(value(0, 27), 1);
    EXPECT_EQ(value(27, 60), 2);
}

// guards against: clicks. packets of one capture follow each other, though their times may be a little
// off, and Windows's clock and the count of frames part slowly
// expected: no gap and no overlap, and times that stay with Windows's clock
// how: two inputs whose times jitter and run 1% fast, over 2 s, by which they are 20 frames off
TEST_F(SoundMixerTest, KeepsPacketsTogetherWhileTheClockDrifts)
{
    const std::size_t one = mixer_.add_input();
    const std::size_t two = mixer_.add_input();
    std::size_t frames = 0;
    SoundMixer mixer{1, 1000, [&](const SoundMixer::Packet& sum) {
                         for (std::size_t i = 0; i < sum.frames; ++i) {
                             EXPECT_EQ(sum.samples[i], 2) << frames + i;
                         }
                         const double expected = static_cast<double>(frames) * kFrame * 1.01;
                         EXPECT_LT(std::abs(static_cast<double>(sum.time - kStart) - expected), 3.0 * kFrame);
                         frames += sum.frames;
                     }};
    ASSERT_EQ(mixer.add_input(), one);
    ASSERT_EQ(mixer.add_input(), two);
    const std::vector<float> samples(10, 1);
    for (std::uint64_t i = 0; i < 200; ++i) {
        const std::uint64_t time = kStart + i * kPacket * 101 / 100;
        mixer.add(one, {time + i % 2 * kFrame, 10, samples.data()});
        mixer.add(two, {time + i % 3 * kFrame / 2, 10, samples.data()});
    }
    EXPECT_EQ(frames, 2000u);
}

// guards against: minutes of silence held in memory, or sound at the wrong time, after both paused
// expected: what was there comes out, and the sound after the gap has its own time
// how: two inputs that go on after a minute
TEST_F(SoundMixerTest, GoesOnAfterALongGap)
{
    const std::size_t one = mixer_.add_input();
    const std::size_t two = mixer_.add_input();
    add(one, kStart, 1);
    add(two, kStart, 1);
    add(one, kStart + 6000 * kPacket, 1);
    add(two, kStart + 6000 * kPacket, 1);
    EXPECT_EQ(times_, (std::vector{kStart, kStart + 6000 * kPacket}));
    EXPECT_EQ(value(60'000, 60'010), 2);
}

// a stereo sound's samples stay on their sides
TEST_F(SoundMixerTest, KeepsTheChannelsApart)
{
    std::vector<float> heard;
    SoundMixer mixer{2, 1000, [&](const SoundMixer::Packet& sum) {
                         heard.assign(sum.samples, sum.samples + sum.frames * 2);
                     }};
    const std::vector<float> samples{1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2};
    for (const std::size_t input : {mixer.add_input(), mixer.add_input()}) {
        mixer.add(input, {kStart, 10, samples.data()});
    }
    ASSERT_EQ(heard.size(), 20u);
    for (std::size_t i = 0; i < 20; i += 2) {
        EXPECT_EQ(heard[i], 2);
        EXPECT_EQ(heard[i + 1], 4);
    }
}

TEST_F(SoundMixerTest, TakesOnlySoManyCaptures)
{
    for (std::size_t i = 0; i < SoundMixer::kMaxInputs; ++i) {
        EXPECT_EQ(mixer_.add_input(), i);
    }
    EXPECT_THROW(mixer_.add_input(), std::logic_error);
    mixer_.remove_input(7);
    EXPECT_EQ(mixer_.add_input(), 7u);
}

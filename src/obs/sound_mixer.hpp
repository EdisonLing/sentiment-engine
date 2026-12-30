// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace sentiment::obs {

// adds several captures of sound up to one. each capture has packets of its own, which start at other
// moments than those of the others, so they are laid on one timeline by their time
class SoundMixer {
public:
    // the most captures at once
    static constexpr std::size_t kMaxInputs = 32;

    // a piece of sound
    struct Packet {
        // when its first frame was played, in the 100 ns Windows counts in
        std::uint64_t time = 0;
        // for how many moments it has samples
        std::size_t frames = 0;
        // the samples of all channels, one frame after another; null if it is silent
        const float* samples = nullptr;
    };

    // given the sum, piece by piece in the order of time. silence isn't handed over
    using Output = std::function<void(const Packet& sum)>;

    // a mixer without inputs, for sound of this form
    SoundMixer(std::size_t channels, std::uint32_t sample_rate, Output output);

    // a number for a capture that starts, below kMaxInputs; throws std::logic_error if none is free
    std::size_t add_input();

    // the capture ended: nobody waits for its packets any more, and its number is free
    void remove_input(std::size_t input);

    // takes a packet of the capture. the sum is handed over once every capture gave its part, or
    // when one that lags has been waited for long enough. the packets of a lone capture pass as they are
    void add(std::size_t input, const Packet& packet);

private:
    // a capture
    struct Input {
        bool used = false;
        // whether it gave a packet yet
        bool started = false;
        // the frame of the timeline its next packet starts at
        std::int64_t next = 0;
    };

    // where on the timeline the packet goes: right behind the one before, unless there is a gap
    std::int64_t place(std::size_t input, const Packet& packet);

    // adds the packet to the sum from this frame on, but for what was handed over already
    void lay(const Packet& packet, std::int64_t from);

    // hands over what is complete or has waited long enough
    void hand_over();

    // hands over this many frames from the start of the sum
    void hand_over(std::size_t frames);

    // the frame that is played at this time, and the other way round
    std::int64_t frame_at(std::uint64_t time) const;
    std::uint64_t time_of(std::int64_t frame) const;

    const std::size_t channels_;
    const std::uint32_t sample_rate_;
    const Output output_;
    std::array<Input, kMaxInputs> inputs_;
    // how many of them are used
    std::size_t used_ = 0;
    // the sum so far, and the frame of the timeline it starts at
    std::vector<float> sum_;
    std::int64_t start_ = 0;
    // how far the clock of the captures has moved from counting frames
    std::int64_t drift_ = 0;
};

} // namespace sentiment::obs

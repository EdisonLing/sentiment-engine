// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/sound_mixer.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace sentiment::obs {

namespace {

// the 100 ns Windows counts in, in a second
constexpr std::uint64_t kTicksPerSecond = 10'000'000;

// parts of a second: the pieces the sum is handed over in, how far a packet's time may be off before
// it counts as a gap, how long the others wait for a capture that lags, and the longest gap that is
// filled
constexpr std::int64_t kPiecesPerSecond = 100;
constexpr std::int64_t kJitterPerSecond = 100;
constexpr std::int64_t kWaitsPerSecond = 20;
constexpr std::int64_t kGapsPerSecond = 1;

} // namespace

// nothing is taken yet
SoundMixer::SoundMixer(std::size_t channels, std::uint32_t sample_rate, Output output)
    : channels_{channels}
    , sample_rate_{sample_rate}
    , output_{std::move(output)}
{
}

// the lowest free one
std::size_t SoundMixer::add_input()
{
    const auto free = std::find_if(inputs_.begin(), inputs_.end(), [](const Input& input) { return !input.used; });
    if (free == inputs_.end()) {
        throw std::logic_error{"more captures than the mixer takes"};
    }
    *free = {.used = true};
    ++used_;
    return static_cast<std::size_t>(free - inputs_.begin());
}

// what it gave stays in the sum
void SoundMixer::remove_input(std::size_t input)
{
    inputs_[input] = {};
    --used_;
    hand_over();
}

// a lone capture needs no sum, and starts the timeline for those that come
void SoundMixer::add(std::size_t input, const Packet& packet)
{
    if (used_ == 1 && sum_.empty()) {
        if (packet.samples != nullptr) {
            output_(packet);
        }
        drift_ = 0;
        start_ = frame_at(packet.time) + static_cast<std::int64_t>(packet.frames);
        inputs_[input].started = true;
        inputs_[input].next = start_;
        return;
    }
    const std::int64_t from = place(input, packet);
    inputs_[input].started = true;
    inputs_[input].next = from + static_cast<std::int64_t>(packet.frames);
    lay(packet, from);
    hand_over();
}

// the captures have one clock, so the first of them tells the drift for all. without it the time and
// the count of frames would part more and more, and a packet now and then would look like a gap
std::int64_t SoundMixer::place(std::size_t input, const Packet& packet)
{
    const std::int64_t frame = frame_at(packet.time);
    if (!inputs_[input].started) {
        return frame - drift_;
    }
    const std::int64_t next = inputs_[input].next;
    if (std::abs(frame - drift_ - next) > sample_rate_ / kJitterPerSecond) {
        return frame - drift_;
    }
    const auto first = std::find_if(inputs_.begin(), inputs_.end(), [](const Input& other) { return other.used; });
    if (first == inputs_.begin() + static_cast<std::ptrdiff_t>(input)) {
        drift_ = frame - next;
    }
    return next;
}

// the sum gets longer with silence until the packet fits in. after a long gap it starts anew
void SoundMixer::lay(const Packet& packet, std::int64_t from)
{
    const std::int64_t end = start_ + static_cast<std::int64_t>(sum_.size() / channels_);
    if (from - end > sample_rate_ / kGapsPerSecond) {
        hand_over(sum_.size() / channels_);
        start_ = from;
    }
    const std::int64_t late = std::max<std::int64_t>(start_ - from, 0);
    const auto frames = static_cast<std::int64_t>(packet.frames);
    if (late >= frames) {
        return;
    }
    const auto at = static_cast<std::size_t>(from + late - start_) * channels_;
    const auto skipped = static_cast<std::size_t>(late) * channels_;
    const std::size_t count = packet.frames * channels_ - skipped;
    sum_.resize(std::max(sum_.size(), at + count));
    if (packet.samples != nullptr) {
        for (std::size_t i = 0; i < count; ++i) {
            sum_[at + i] += packet.samples[skipped + i];
        }
    }
}

// in whole pieces while there are several captures, as a few frames at a time would be a lot of work
void SoundMixer::hand_over()
{
    const auto length = static_cast<std::int64_t>(sum_.size() / channels_);
    if (used_ < 2) {
        hand_over(static_cast<std::size_t>(length));
        return;
    }
    std::int64_t complete = length;
    for (const Input& input : inputs_) {
        if (input.used) {
            complete = std::min(complete, input.started ? input.next - start_ : 0);
        }
    }
    const std::int64_t piece = sample_rate_ / kPiecesPerSecond;
    const std::int64_t ready = std::max(complete, length - sample_rate_ / kWaitsPerSecond);
    for (std::int64_t left = ready; left >= piece; left -= piece) {
        hand_over(static_cast<std::size_t>(piece));
    }
}

// silence is left out, as nobody needs it
void SoundMixer::hand_over(std::size_t frames)
{
    const auto end = sum_.begin() + static_cast<std::ptrdiff_t>(frames * channels_);
    if (std::any_of(sum_.begin(), end, [](float sample) { return sample != 0; })) {
        output_({time_of(start_ + drift_), frames, sum_.data()});
    }
    sum_.erase(sum_.begin(), end);
    start_ += static_cast<std::int64_t>(frames);
}

// the whole seconds by themselves, as the product would get too large after months. rounded, so
// packets that follow each other do so here too
std::int64_t SoundMixer::frame_at(std::uint64_t time) const
{
    const std::uint64_t rest = (time % kTicksPerSecond * sample_rate_ + kTicksPerSecond / 2) / kTicksPerSecond;
    return static_cast<std::int64_t>(time / kTicksPerSecond * sample_rate_ + rest);
}

// the same way back
std::uint64_t SoundMixer::time_of(std::int64_t frame) const
{
    const auto count = static_cast<std::uint64_t>(frame);
    return count / sample_rate_ * kTicksPerSecond + count % sample_rate_ * kTicksPerSecond / sample_rate_;
}

} // namespace sentiment::obs

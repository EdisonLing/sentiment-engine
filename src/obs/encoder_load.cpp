// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_load.hpp"

namespace sentiment::obs {

// back to keeping up
void EncoderLoad::restart(const FrameCounts& now)
{
    *this = EncoderLoad{};
    last_ = now;
}

// only a full row of checks against the current answer changes it. a late frame may be skipped just
// after the check that counted it as late, but at most a few are on their way to the encoder, so that
// can't make a full row
bool EncoderLoad::update(const FrameCounts& now)
{
    if (now.total < last_.total || now.skipped < last_.skipped || now.late < last_.late) {
        const bool was_behind = behind_;
        restart(now);
        return was_behind;
    }
    const double frames = now.total - last_.total;
    const std::uint32_t skipped = now.skipped - last_.skipped;
    const std::uint32_t late = now.late - last_.late;
    const std::uint32_t too_slow_for = skipped > late ? skipped - late : 0;
    last_ = now;
    skipping_ = too_slow_for > 0 && too_slow_for >= frames * kSkippedShare;
    against_ = skipping_ == behind_ ? 0 : against_ + 1;
    if (against_ < kChecksToTell) {
        return false;
    }
    behind_ = skipping_;
    against_ = 0;
    return true;
}

// the answer told last
bool EncoderLoad::behind() const
{
    return behind_;
}

// a spike counts here
bool EncoderLoad::struggling() const
{
    return skipping_ || behind_;
}

} // namespace sentiment::obs

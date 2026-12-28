// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_load.hpp"

#include <cstdio>

namespace sentiment::obs {

namespace {

// the share of a check's frames that has to be repeated for a line in the log, and how far behind the
// encoder has to be. a few frames are always on their way to it
constexpr double kNotableShare = 0.02;
constexpr double kNotableSeconds = 0.25;

// whether a count is lower than it was
bool went_back(const FrameCounts& now, const FrameCounts& last)
{
    return now.due < last.due || now.encoded < last.encoded || now.repeated < last.repeated || now.late < last.late;
}

} // namespace

// back to keeping up
void EncoderLoad::restart(const FrameCounts& now)
{
    *this = EncoderLoad{};
    start_ = now;
    last_ = now;
}

// only a full row of checks against the current answer changes it. an encoder that got through more
// than was due had frames left at the start, so it has none left now
bool EncoderLoad::update(const FrameCounts& now)
{
    if (went_back(now, last_)) {
        const bool was_behind = behind_;
        restart(now);
        return was_behind;
    }
    const std::uint32_t due = now.due - start_.due;
    const std::uint32_t encoded = now.encoded - start_.encoded;
    if (encoded > due) {
        start_ = now;
    }
    const double frames_behind = encoded < due ? due - encoded : 0;
    check_ = {now.due - last_.due, now.encoded - last_.encoded, now.repeated - last_.repeated, now.late - last_.late,
              now.frame_rate > 0 ? frames_behind / now.frame_rate : 0};
    last_ = now;
    against_ = (check_.seconds_behind >= kSecondsToTell) == behind_ ? 0 : against_ + 1;
    if (against_ < kChecksToTell) {
        return false;
    }
    behind_ = !behind_;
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
    return behind_ || check_.seconds_behind >= kSecondsToTell;
}

// kept by update
const EncoderLoad::Check& EncoderLoad::last_check() const
{
    return check_;
}

// a check without frames has nothing to say
bool is_notable(const EncoderLoad::Check& check)
{
    return check.seconds_behind >= kNotableSeconds ||
           (check.repeated > 0 && check.repeated >= check.due * kNotableShare);
}

// one line with all of it
std::string describe(const EncoderLoad::Check& check)
{
    char line[160];
    std::snprintf(line, sizeof line, "encoder check: %u frames due, %u encoded, %u repeated, %u drawn late, %.2f s behind",
                  check.due, check.encoded, check.repeated, check.late, check.seconds_behind);
    return line;
}

} // namespace sentiment::obs

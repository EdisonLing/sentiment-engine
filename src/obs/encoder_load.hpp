// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>

namespace sentiment::obs {

// what libobs has counted: the frames that were due, how many the video encoder got through, how many
// of those were the frame before again, and how many were drawn late. the counts of due and late
// frames go on when the video is set up anew, the other two start over. libobs repeats a frame when the
// encoder has none free, but also for each frame drawn late, and then often for one more than that. so
// repeated frames don't tell that the encoder is too slow
struct FrameCounts {
    std::uint32_t due = 0;
    std::uint32_t encoded = 0;
    std::uint32_t repeated = 0;
    std::uint32_t late = 0;
    // frames in a second
    double frame_rate = 0;
};

// tells from the frame counts, checked at regular intervals, whether the encoder is too slow for the
// size and frame rate. what counts is how far behind it is: libobs hands it every frame that is due,
// late and repeated ones too, so one that is fast enough gets through all of them, however busy the
// processor is. one that is too slow is further behind every second, and a clip can only be written once
// it has reached the moment of the save.
//
// late frames tell why it is behind. drawing is little work, so if many frames are late then other
// programs have the PC, and the encoder's own thread doesn't get its turn either. does no locking of its
// own
class EncoderLoad {
public:
    // being this far behind counts, which is well before saves run into their timeout
    static constexpr double kSecondsToTell = 2.0;
    // that far behind at this many checks in a row is falling behind, and as many without end it
    static constexpr int kChecksToTell = 10;
    // this share of the frames drawn late in as many checks means that the PC is busy. on one PC it was
    // 93% with a busy processor, and none with a size and frame rate that were too much
    static constexpr double kLateShare = 0.25;

    // what happened since the check before
    struct Check {
        std::uint32_t due = 0;
        std::uint32_t encoded = 0;
        std::uint32_t repeated = 0;
        std::uint32_t late = 0;
        // how far behind the encoder is now
        double seconds_behind = 0;
    };

    // forgets what was seen, and counts from here. needed whenever the encoder starts, as frames that
    // are due meanwhile never reach it
    void restart(const FrameCounts& now);

    // takes in the counts at another check; returns whether behind() changed, which includes
    // its cause. counts that went back
    // belong to a new video setup, which starts over
    bool update(const FrameCounts& now);

    // why the encoder has been too far behind for a while, empty if it hasn't. a busy PC gives way to
    // the settings if the encoder still falls further behind once frames are on time, never the other
    // way round
    std::optional<core::EncoderBehindCause> behind() const;

    // the same, also if it was too far behind only at the last check
    std::optional<core::EncoderBehindCause> struggling() const;

    // the last check
    const Check& last_check() const;

private:
    // the counts when the encoder was last known to have nothing left to do, and at the last check
    FrameCounts start_;
    FrameCounts last_;
    Check check_;
    // the last checks, as many as it takes to tell
    std::deque<Check> recent_;
    std::optional<core::EncoderBehindCause> behind_;
    // how many checks in a row said the opposite of behind_
    int against_ = 0;

    // the frames of the last checks together
    Check recent_frames() const;
    // what those say about why the encoder is behind
    core::EncoderBehindCause likely_cause() const;
};

// whether a check is worth a line in the log: frames were repeated, or the encoder is behind
bool is_notable(const EncoderLoad::Check& check);

// the check as such a line
std::string describe(const EncoderLoad::Check& check);

} // namespace sentiment::obs

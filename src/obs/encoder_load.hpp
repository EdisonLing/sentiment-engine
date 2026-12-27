// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>

namespace sentiment::obs {

// how many frames the video encoder was given since the video was set up, and for how many of those
// libobs encoded the frame before again. it does that when the encoder is too slow, but also for most
// frames that were drawn late, as when other programs keep the processor busy. those are in `late`,
// which goes on counting when the video is set up anew
struct FrameCounts {
    std::uint32_t total = 0;
    std::uint32_t skipped = 0;
    std::uint32_t late = 0;
};

// tells from the frame counts, checked at regular intervals, whether the encoder is too slow for the
// size and frame rate. a short spike (a game that loads) doesn't count, and neither does a short
// relief end it. frames that were drawn late aren't the encoder's fault and don't count either. does
// no locking of its own
class EncoderLoad {
public:
    // skipping at this many checks in a row is falling behind, and as many without end it
    static constexpr int kChecksToTell = 10;
    // the share of a check's frames that counts as skipping
    static constexpr double kSkippedShare = 0.02;

    // forgets what was seen, and counts from here
    void restart(const FrameCounts& now);

    // takes in the counts at another check; returns whether behind() changed. counts that went back
    // belong to a new video setup, which starts over
    bool update(const FrameCounts& now);

    // whether the encoder has been too slow for a while
    bool behind() const;

    // whether it was too slow at the last check, or has been for a while
    bool struggling() const;

private:
    FrameCounts last_;
    bool behind_ = false;
    bool skipping_ = false;
    // how many checks in a row said the opposite of behind_
    int against_ = 0;
};

} // namespace sentiment::obs

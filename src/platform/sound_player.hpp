// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <vector>

namespace sentiment::platform {

// plays one short sound on Windows's default output device. Windows plays one such sound per
// process at a time, so use one player
class SoundPlayer {
public:
    // wav is a whole WAV file
    explicit SoundPlayer(std::vector<std::byte> wav);

    // stops the sound if it is still playing
    ~SoundPlayer();

    SoundPlayer(const SoundPlayer&) = delete;
    SoundPlayer& operator=(const SoundPlayer&) = delete;

    // starts the sound and returns at once; one that is still playing starts over. without an
    // output device nothing is heard
    void play();

private:
    std::vector<std::byte> wav_;
};

} // namespace sentiment::platform

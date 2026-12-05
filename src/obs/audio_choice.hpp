// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

namespace sentiment::obs {

// the audio device to capture
struct AudioChoice {
    // a device's id, core::kDefaultAudioDevice or core::kNoAudioDevice
    std::string id;
    // the chosen device isn't there, so Windows's default stands in for it
    bool stand_in = false;

    bool operator==(const AudioChoice&) const = default;
};

// what to capture when chosen_id is asked for and these devices are there: the choice itself if it
// is one of them, the default or none, and otherwise the default standing in
AudioChoice choose_audio_device(const std::vector<std::string>& ids, const std::string& chosen_id);

} // namespace sentiment::obs

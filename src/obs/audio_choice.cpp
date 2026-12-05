// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/audio_choice.hpp"

#include "core/engine_types.hpp"

#include <algorithm>

namespace sentiment::obs {

// the two special ids need no device to be there
AudioChoice choose_audio_device(const std::vector<std::string>& ids, const std::string& chosen_id)
{
    if (chosen_id == core::kNoAudioDevice || chosen_id == core::kDefaultAudioDevice ||
        std::find(ids.begin(), ids.end(), chosen_id) != ids.end()) {
        return {chosen_id};
    }
    return {core::kDefaultAudioDevice, true};
}

} // namespace sentiment::obs

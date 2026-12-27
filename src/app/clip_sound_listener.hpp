// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"
#include "core/save_sound.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace sentiment::app {

// the sound as a WAV file in memory (48 kHz, mono, 16 bit), made by calculation so there is no
// recording to license. not for off, which has no sound: throws std::invalid_argument
std::vector<std::byte> make_save_sound(core::SaveSound sound);

// plays a sound when a clip was saved, unless the sound would be recorded
class ClipSoundListener final : public core::EngineListener {
public:
    // stays_out has the capture leave the engine's own sound out and says whether it does. play must
    // return at once
    ClipSoundListener(std::function<bool()> stays_out, std::function<void()> play);

    // plays the sound, if it stays out of the next clips
    void on_clip_saved(const core::ClipInfo& clip) override;

private:
    std::function<bool()> stays_out_;
    std::function<void()> play_;
};

} // namespace sentiment::app

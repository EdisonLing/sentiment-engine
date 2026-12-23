// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine.hpp"
#include "core/engine_listener.hpp"
#include "core/save_sound.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace sentiment::app {

// the sound as a WAV file in memory (48 kHz, mono, 16 bit), made by calculation so there is no
// recording to license. not for off, which has no sound: throws std::invalid_argument
std::vector<std::byte> make_save_sound(core::SaveSound sound);

// plays a sound when a clip was saved, unless the sound would be recorded: the capture leaves the
// engine's own sound out while it follows Windows's default device, but not when the device the
// sound plays on was chosen by its id
class ClipSoundListener final : public core::EngineListener {
public:
    // play must return at once; the engine must outlive this
    ClipSoundListener(const core::Engine& engine, std::function<void()> play);

    // plays the sound, if it stays out of the next clips
    void on_clip_saved(const core::ClipInfo& clip) override;

private:
    // whether what is captured now leaves the sound out
    bool stays_out_of_clips() const;

    const core::Engine& engine_;
    std::function<void()> play_;
};

} // namespace sentiment::app

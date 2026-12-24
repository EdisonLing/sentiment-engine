// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::obs {

// the makers of hardware encoders, for turning one off when its encoder keeps failing (software
// can't be turned off: it is the encoder that always works)
enum class EncoderVendor {
    nvidia,
    amd,
    intel,
};

// the H.264 encoders to try, best first, from the encoder ids libobs offers: hardware (NVIDIA,
// AMD, then Intel), since it barely loads the CPU or the game, then x264 (software), which is
// last because it always works. ids that aren't in the preference list are left out. a hardware
// id being offered doesn't prove it can open here: the AMD and NVIDIA encoders refuse to open on
// another GPU than the one libobs renders on, and any can fail when its GPU has no free encoder
// session, so the caller tries each in turn until one opens and starts. the encoders of the
// disabled vendors are left out
std::vector<std::string_view> video_encoder_candidates(std::span<const std::string> available,
                                                       std::span<const EncoderVendor> disabled = {});

// whether libobs's encoder with this id makes its next frame a keyframe when its settings are
// applied again while it runs. libobs has no other way to ask for one
bool makes_keyframe_on_update(std::string_view id);

} // namespace sentiment::obs

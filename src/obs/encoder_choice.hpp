// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::obs {

// the H.264 encoders to try, best first, from the encoder ids libobs offers: hardware (NVIDIA,
// AMD, then Intel), since it barely loads the CPU or the game, then x264 (software), which is
// last because it always works. ids that aren't in the preference list are left out. a hardware
// id being offered doesn't prove it can open here: the AMD and NVIDIA encoders refuse to open on
// another GPU than the one libobs renders on, and any can fail when its GPU has no free encoder
// session, so the caller tries each in turn until one opens and starts
std::vector<std::string_view> video_encoder_candidates(std::span<const std::string> available);

} // namespace sentiment::obs

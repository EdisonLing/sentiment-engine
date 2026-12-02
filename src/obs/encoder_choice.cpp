// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_choice.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::obs {

namespace {

// best first. the texture encoders take frames straight from the GPU; libobs switches them to
// their CPU-copy variants (_soft, _fallback) by itself when it has to, so those aren't listed.
// obs_qsv11 (without _v2) is deprecated
constexpr std::string_view kPreferredEncoders[] = {
    "obs_nvenc_h264_tex",
    "h264_texture_amf",
    "obs_qsv11_v2",
    "obs_x264",
};

} // namespace

// the preferred ids that libobs offers, in preference order
std::vector<std::string_view> video_encoder_candidates(std::span<const std::string> available)
{
    std::vector<std::string_view> candidates;
    for (const std::string_view id : kPreferredEncoders) {
        if (std::ranges::find(available, id) != available.end()) {
            candidates.push_back(id);
        }
    }
    return candidates;
}

} // namespace sentiment::obs

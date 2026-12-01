// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_choice.hpp"

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>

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

// the first preferred id that libobs offers
std::optional<std::string_view> choose_video_encoder(std::span<const std::string> available)
{
    for (const std::string_view id : kPreferredEncoders) {
        if (std::ranges::find(available, id) != available.end()) {
            return id;
        }
    }
    return std::nullopt;
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_choice.hpp"

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::obs {

namespace {

// best first. the texture encoders take frames straight from the GPU; libobs switches them to
// their CPU-copy variants (_soft, _fallback) by itself when it has to, so those aren't listed.
// obs_qsv11 (without _v2) is deprecated
struct PreferredEncoder {
    std::string_view id;
    // none for software
    std::optional<EncoderVendor> vendor;
};

constexpr PreferredEncoder kPreferredEncoders[] = {
    {"obs_nvenc_h264_tex", EncoderVendor::nvidia},
    {"h264_texture_amf", EncoderVendor::amd},
    {"obs_qsv11_v2", EncoderVendor::intel},
    {"obs_x264", std::nullopt},
};

} // namespace

// the preferred ids that libobs offers and the user hasn't turned off, in preference order
std::vector<std::string_view> video_encoder_candidates(std::span<const std::string> available,
                                                       std::span<const EncoderVendor> disabled)
{
    std::vector<std::string_view> candidates;
    for (const PreferredEncoder& encoder : kPreferredEncoders) {
        const bool turned_off = encoder.vendor && std::ranges::find(disabled, *encoder.vendor) != disabled.end();
        if (!turned_off && std::ranges::find(available, encoder.id) != available.end()) {
            candidates.push_back(encoder.id);
        }
    }
    return candidates;
}

} // namespace sentiment::obs

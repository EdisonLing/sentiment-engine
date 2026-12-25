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
    // see makes_keyframe_on_update
    bool keyframe_on_update;
};

// keyframe_on_update is read from libobs 33.0.3's nvenc_update and amf_avc_update, which force an
// IDR frame at constant bitrate. x264 only takes the new settings, and Quick Sync resets its
// encoder without promising a keyframe. only AMD's was seen working
constexpr PreferredEncoder kPreferredEncoders[] = {
    {"obs_nvenc_h264_tex", EncoderVendor::nvidia, true},
    {"h264_texture_amf", EncoderVendor::amd, true},
    {"obs_qsv11_v2", EncoderVendor::intel, false},
    {"obs_x264", std::nullopt, false},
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

// what the list says; an encoder that isn't in it is never used
bool makes_keyframe_on_update(std::string_view id)
{
    const auto encoder = std::ranges::find(kPreferredEncoders, id, &PreferredEncoder::id);
    return encoder != std::end(kPreferredEncoders) && encoder->keyframe_on_update;
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sentiment::obs {

// picks the H.264 encoder from the encoder ids libobs offers: hardware first (NVIDIA, AMD, then
// Intel), since it barely loads the CPU or the game, then x264 (software). nullopt if none of
// them is offered. a hardware id being offered doesn't prove its GPU can open a session; the
// caller handles that when the encoder starts
std::optional<std::string_view> choose_video_encoder(std::span<const std::string> available);

} // namespace sentiment::obs

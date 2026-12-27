// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>

namespace sentiment::core {

// the largest picture H.264 hardware encoders take (4096 x 2304 covers 4K and 1440p ultrawide), and
// the smallest one worth recording
inline constexpr std::uint32_t kMinPictureSide = 128;
inline constexpr std::uint32_t kMaxPictureWidth = 4096;
inline constexpr std::uint32_t kMaxPictureHeight = 2304;

// the size of a recorded picture, in pixels
struct PictureSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    bool operator==(const PictureSize&) const = default;
};

// the size to record a screen of this size at: its own, or one of the same shape within the limits if
// it is larger. a few pixels may go, as video formats store colour for pairs of pixels and libobs only
// takes widths that are a multiple of 4
constexpr PictureSize fit_picture_size(PictureSize screen)
{
    std::uint64_t width = std::max(screen.width, 1u);
    std::uint64_t height = std::max(screen.height, 1u);
    if (width > kMaxPictureWidth || height > kMaxPictureHeight) {
        // the side that is further over its limit decides
        if (width * kMaxPictureHeight >= height * kMaxPictureWidth) {
            height = height * kMaxPictureWidth / width;
            width = kMaxPictureWidth;
        } else {
            width = width * kMaxPictureHeight / height;
            height = kMaxPictureHeight;
        }
    }
    return {std::max(static_cast<std::uint32_t>(width) / 4 * 4, kMinPictureSide),
            std::max(static_cast<std::uint32_t>(height) / 2 * 2, kMinPictureSide)};
}

} // namespace sentiment::core

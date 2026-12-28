// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/picture_size.hpp"

#include <gtest/gtest.h>

using sentiment::core::fit_picture_size;
using sentiment::core::PictureSize;

TEST(PictureSizeTest, KeepsTheSizeOfAScreenWithinTheLimits)
{
    for (const PictureSize size : {PictureSize{1920, 1080}, PictureSize{2560, 1440}, PictureSize{3440, 1440},
                                   PictureSize{3840, 2160}, PictureSize{4096, 2304}, PictureSize{1080, 1920}}) {
        EXPECT_EQ(fit_picture_size(size), size) << size.width << "x" << size.height;
    }
}

// guards against: a screen that is too large for the encoder cut off, stretched, or refused so that
// clipping stops
// expected: the largest size of the same shape within both limits
// how: screens over the width, over the height only (turned on its side), and over both
TEST(PictureSizeTest, ScalesALargerScreenDownInItsOwnShape)
{
    EXPECT_EQ(fit_picture_size({5120, 1440}), (PictureSize{4096, 1152}));
    EXPECT_EQ(fit_picture_size({2160, 3840}), (PictureSize{1296, 2304}));
    EXPECT_EQ(fit_picture_size({5120, 2880}), (PictureSize{4096, 2304}));
    EXPECT_EQ(fit_picture_size({7680, 4320}), (PictureSize{4096, 2304}));
    EXPECT_EQ(fit_picture_size({7680, 2160}), (PictureSize{4096, 1152}));
}

// guards against: a size the video format or libobs can't take. libobs cuts the width to a multiple of 4
// by itself, and would then scale the whole picture by a hair
// expected: the width is a multiple of 4 and the height even, never larger than the screen
// how: odd sizes, also ones that become odd by scaling
TEST(PictureSizeTest, RoundsDownToWhatCanBeEncoded)
{
    EXPECT_EQ(fit_picture_size({1366, 768}), (PictureSize{1364, 768}));
    EXPECT_EQ(fit_picture_size({1367, 769}), (PictureSize{1364, 768}));
    for (std::uint32_t width = 4097; width < 9000; width += 119) {
        const PictureSize size = fit_picture_size({width, 1441});
        EXPECT_EQ(size.width % 4, 0u);
        EXPECT_EQ(size.height % 2, 0u);
        EXPECT_LE(size.width, 4096u);
        EXPECT_LE(size.height, 1440u);
    }
}

TEST(PictureSizeTest, NeverGoesBelowTheSmallestPicture)
{
    EXPECT_EQ(fit_picture_size({0, 0}), (PictureSize{128, 128}));
    EXPECT_EQ(fit_picture_size({100000, 200}), (PictureSize{4096, 128}));
}

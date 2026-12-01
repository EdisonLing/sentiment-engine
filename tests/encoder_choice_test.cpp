// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_choice.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using sentiment::obs::choose_video_encoder;

// guards against: a PC with a hardware encoder recording on the CPU, which costs game frames
// expected: with every encoder offered, hardware wins, in the order NVIDIA, AMD, Intel
// how: offer all of them, then remove the winner each time
TEST(EncoderChoiceTest, PrefersHardwareInVendorOrder)
{
    std::vector<std::string> available{"obs_x264", "obs_qsv11_v2", "h264_texture_amf", "obs_nvenc_h264_tex"};
    EXPECT_EQ(choose_video_encoder(available), "obs_nvenc_h264_tex");
    available.pop_back();
    EXPECT_EQ(choose_video_encoder(available), "h264_texture_amf");
    available.pop_back();
    EXPECT_EQ(choose_video_encoder(available), "obs_qsv11_v2");
}

// guards against: no recording at all on a PC without a supported GPU encoder
// expected: x264 is picked when no hardware encoder is offered
// how: offer x264 next to ids that aren't in the preference list
TEST(EncoderChoiceTest, FallsBackToSoftware)
{
    const std::vector<std::string> available{"ffmpeg_aac", "h264_fallback_amf", "obs_qsv11", "obs_x264"};
    EXPECT_EQ(choose_video_encoder(available), "obs_x264");
}

TEST(EncoderChoiceTest, NoneWhenNothingUsableIsOffered)
{
    const std::vector<std::string> available{"ffmpeg_aac", "obs_nvenc_h264_soft"};
    EXPECT_EQ(choose_video_encoder(available), std::nullopt);
    EXPECT_EQ(choose_video_encoder({}), std::nullopt);
}

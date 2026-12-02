// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_choice.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

using sentiment::obs::video_encoder_candidates;
using Ids = std::vector<std::string_view>;

// guards against: a PC with a hardware encoder recording on the CPU, which costs game frames
// expected: with every encoder offered, hardware comes first in the order NVIDIA, AMD, Intel, and
// x264 last
// how: offer all of them in a scrambled order
TEST(EncoderChoiceTest, ListsHardwareInVendorOrderThenSoftware)
{
    const std::vector<std::string> available{"obs_x264", "obs_qsv11_v2", "h264_texture_amf", "obs_nvenc_h264_tex"};
    EXPECT_EQ(video_encoder_candidates(available),
              (Ids{"obs_nvenc_h264_tex", "h264_texture_amf", "obs_qsv11_v2", "obs_x264"}));
}

// guards against: no recording on a PC where the hardware encoders are missing or can't open
// expected: x264 stays a candidate when it is the only usable id, and unlisted ids are left out
// how: offer x264 next to ids that aren't in the preference list
TEST(EncoderChoiceTest, KeepsSoftwareAndDropsUnlistedIds)
{
    const std::vector<std::string> available{"ffmpeg_aac", "h264_fallback_amf", "obs_qsv11", "obs_x264"};
    EXPECT_EQ(video_encoder_candidates(available), Ids{"obs_x264"});
}

TEST(EncoderChoiceTest, EmptyWhenNothingUsableIsOffered)
{
    const std::vector<std::string> available{"ffmpeg_aac", "obs_nvenc_h264_soft"};
    EXPECT_TRUE(video_encoder_candidates(available).empty());
    EXPECT_TRUE(video_encoder_candidates({}).empty());
}

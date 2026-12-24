// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_choice.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

using sentiment::obs::EncoderVendor;
using sentiment::obs::makes_keyframe_on_update;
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

// guards against: a user who turned a vendor's encoder off still getting it, so a failing hardware
// encoder keeps breaking their recordings
// expected: the disabled vendors' encoders are left out and the order of the rest stays; software
// is never left out
// how: offer every encoder and disable each vendor in turn, then all of them
TEST(EncoderChoiceTest, LeavesOutDisabledVendors)
{
    const std::vector<std::string> available{"obs_x264", "obs_qsv11_v2", "h264_texture_amf", "obs_nvenc_h264_tex"};
    const std::vector<EncoderVendor> nvidia{EncoderVendor::nvidia};
    const std::vector<EncoderVendor> amd_and_intel{EncoderVendor::amd, EncoderVendor::intel};
    const std::vector<EncoderVendor> all{EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};

    EXPECT_EQ(video_encoder_candidates(available, nvidia), (Ids{"h264_texture_amf", "obs_qsv11_v2", "obs_x264"}));
    EXPECT_EQ(video_encoder_candidates(available, amd_and_intel), (Ids{"obs_nvenc_h264_tex", "obs_x264"}));
    EXPECT_EQ(video_encoder_candidates(available, all), Ids{"obs_x264"});
}

// guards against: updating an encoder that gains nothing from it (Quick Sync resets itself), or
// never asking one that can start a recording at once
// expected: NVIDIA's and AMD's can, the others and unknown ids can't
// how: ask for each id
TEST(EncoderChoiceTest, KnowsWhichEncodersMakeAKeyframeOnUpdate)
{
    EXPECT_TRUE(makes_keyframe_on_update("obs_nvenc_h264_tex"));
    EXPECT_TRUE(makes_keyframe_on_update("h264_texture_amf"));
    EXPECT_FALSE(makes_keyframe_on_update("obs_qsv11_v2"));
    EXPECT_FALSE(makes_keyframe_on_update("obs_x264"));
    EXPECT_FALSE(makes_keyframe_on_update("something else"));
}

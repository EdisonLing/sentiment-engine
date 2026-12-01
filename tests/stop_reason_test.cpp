// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/stop_reason.hpp"

#include <gtest/gtest.h>
#include <obs-defs.h>

using sentiment::core::StopReason;
using sentiment::obs::to_stop_reason;

// guards against: the app showing the wrong cause when a recording or the buffer stops (e.g.
// "encoder failed" for a full disk), so the user can't fix it
// expected: every libobs code with a matching reason maps to it
// how: check each code against its reason
TEST(StopReasonTest, MapsKnownCodes)
{
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_SUCCESS), StopReason::requested);
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_BAD_PATH), StopReason::bad_path);
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_NO_SPACE), StopReason::disk_full);
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_ENCODE_ERROR), StopReason::encoder_failed);
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_UNSUPPORTED), StopReason::unsupported);
}

TEST(StopReasonTest, OtherCodesAreUnknown)
{
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_ERROR), StopReason::unknown);
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_CONNECT_FAILED), StopReason::unknown);
    EXPECT_EQ(to_stop_reason(OBS_OUTPUT_DISCONNECTED), StopReason::unknown);
    EXPECT_EQ(to_stop_reason(-1000), StopReason::unknown);
}

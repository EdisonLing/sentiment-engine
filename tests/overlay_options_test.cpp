// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/overlay_options.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace {

using sentiment::overlay::Corner;
using sentiment::overlay::OptionsError;
using sentiment::overlay::OverlayOptions;
using sentiment::overlay::overlay_usage;
using sentiment::overlay::parse_overlay_options;

// the message of the OptionsError the arguments cause, or nothing if they parse
std::optional<std::string> parse_error(const std::vector<std::string>& arguments)
{
    try {
        parse_overlay_options(arguments);
    } catch (const OptionsError& error) {
        return error.what();
    }
    return std::nullopt;
}

} // namespace

TEST(OverlayOptionsTest, DefaultsToThePrimaryMonitorsTopLeftWithTheDot)
{
    const OverlayOptions options = parse_overlay_options({});
    EXPECT_EQ(options.corner, Corner::top_left);
    EXPECT_TRUE(options.primary_monitor);
    EXPECT_TRUE(options.show_idle_dot);
}

TEST(OverlayOptionsTest, ReadsEveryOption)
{
    const OverlayOptions options = parse_overlay_options({"--corner", "bottom-right", "--monitor", "2", "--quiet"});
    EXPECT_EQ(options.corner, Corner::bottom_right);
    EXPECT_EQ(options.monitor, 2u);
    EXPECT_FALSE(options.primary_monitor);
    EXPECT_FALSE(options.show_idle_dot);

    EXPECT_EQ(parse_overlay_options({"--corner", "top-right"}).corner, Corner::top_right);
    EXPECT_EQ(parse_overlay_options({"--corner", "bottom-left"}).corner, Corner::bottom_left);
    EXPECT_EQ(parse_overlay_options({"--monitor", "0"}).monitor, 0u);
    EXPECT_FALSE(parse_overlay_options({"--monitor", "0"}).primary_monitor);
}

// guards against: a mistyped option being ignored, so the overlay starts in the wrong place with
// no hint why
// expected: every mistake is refused with a message that names the option
// how: parse an unknown option, a missing value, a bad corner and bad monitor numbers
TEST(OverlayOptionsTest, RefusesMistakesAndNamesTheOption)
{
    EXPECT_NE(parse_error({"--colour", "red"})->find("--colour"), std::string::npos);
    EXPECT_NE(parse_error({"--corner"})->find("--corner"), std::string::npos);
    EXPECT_NE(parse_error({"--monitor"})->find("--monitor"), std::string::npos);
    EXPECT_NE(parse_error({"--corner", "middle"})->find("middle"), std::string::npos);
    for (const char* bad : {"-1", "64", "two", "", "1.5", "2x"}) {
        EXPECT_NE(parse_error({"--monitor", bad})->find("--monitor"), std::string::npos) << bad;
    }
}

TEST(OverlayOptionsTest, UsageMentionsEveryOption)
{
    for (const char* option : {"--corner", "--monitor", "--quiet", "--start-animation", "--capturable"}) {
        EXPECT_NE(overlay_usage().find(option), std::string::npos) << option;
    }
}

TEST(OverlayOptionsTest, TurnsTheStartAnimationOnOnlyWhenAsked)
{
    using sentiment::overlay::parse_overlay_options;
    EXPECT_FALSE(parse_overlay_options({}).border_animation);
    EXPECT_FALSE(parse_overlay_options({"--start-animation", "off"}).border_animation);
    EXPECT_TRUE(parse_overlay_options({"--start-animation", "border"}).border_animation);
    EXPECT_THROW(parse_overlay_options({"--start-animation", "spin"}), sentiment::overlay::OptionsError);
    EXPECT_THROW(parse_overlay_options({"--start-animation"}), sentiment::overlay::OptionsError);
}

TEST(OverlayOptionsTest, HidesTheOverlayFromCapturesUnlessAsked)
{
    using sentiment::overlay::parse_overlay_options;
    EXPECT_FALSE(parse_overlay_options({}).capturable);
    EXPECT_TRUE(parse_overlay_options({"--capturable"}).capturable);
}

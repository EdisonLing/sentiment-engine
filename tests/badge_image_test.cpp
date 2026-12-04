// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/badge_image.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>

namespace {

using sentiment::overlay::Badge;
using sentiment::overlay::badge_position;
using sentiment::overlay::badge_scale;
using sentiment::overlay::BadgeImage;
using sentiment::overlay::Corner;
using sentiment::overlay::Dot;
using sentiment::overlay::GdiplusSession;
using sentiment::overlay::Notice;
using sentiment::overlay::render_badge;
using sentiment::overlay::ScreenRect;

// one channel of a pixel: 24 alpha, 16 red, 8 green, 0 blue
int channel(std::uint32_t pixel, int shift)
{
    return static_cast<int>((pixel >> shift) & 0xFF);
}

// the pixel at a position
std::uint32_t pixel_at(const BadgeImage& image, int x, int y)
{
    return image.pixels.at(static_cast<std::size_t>(y) * image.width + x);
}

class BadgeImageTest : public ::testing::Test {
protected:
    GdiplusSession gdiplus_;
};

} // namespace

TEST_F(BadgeImageTest, DrawsNothingForAnEmptyBadge)
{
    EXPECT_TRUE(render_badge(Badge{}, Corner::top_left, 1).empty());
}

// guards against: an invisible indicator, or an opaque box around it hiding the screen
// expected: the dot is solid red in the middle and clear in the corners, armed or recording
// how: render each and read the pixels
TEST_F(BadgeImageTest, DrawsASolidRedDotOnAClearBackground)
{
    for (const Dot dot : {Dot::armed, Dot::recording}) {
        const BadgeImage image = render_badge(Badge{dot, {}}, Corner::top_left, 1);
        ASSERT_FALSE(image.empty());
        EXPECT_EQ(channel(pixel_at(image, 0, 0), 24), 0);
        EXPECT_EQ(channel(pixel_at(image, image.width - 1, image.height - 1), 24), 0);

        const std::uint32_t middle = pixel_at(image, image.width / 2, image.height / 2);
        EXPECT_EQ(channel(middle, 24), 255);
        EXPECT_GT(channel(middle, 16), 200);
        EXPECT_LT(channel(middle, 8), 100);
    }
}

// grey, so a paused engine isn't mistaken for one that is clipping
TEST_F(BadgeImageTest, DrawsALightGreyDotWhilePaused)
{
    const BadgeImage image = render_badge(Badge{Dot::paused, {}}, Corner::top_left, 1);
    ASSERT_FALSE(image.empty());
    const std::uint32_t middle = pixel_at(image, image.width / 2, image.height / 2);
    EXPECT_EQ(channel(middle, 24), 255);
    EXPECT_GT(channel(middle, 16), 150);
    EXPECT_GT(channel(middle, 8), 150);
    EXPECT_GT(channel(middle, 0), 150);
}

// the picture keeps its size so a notice beside the dot doesn't jump as it flashes
TEST_F(BadgeImageTest, LeavesTheDotsPlaceClearInTheDarkHalfOfAFlash)
{
    const BadgeImage lit = render_badge(Badge{Dot::armed, {}}, Corner::top_left, 1);
    const BadgeImage dark = render_badge(Badge{Dot::armed, {}, false}, Corner::top_left, 1);
    EXPECT_EQ(dark.width, lit.width);
    EXPECT_EQ(dark.height, lit.height);
    EXPECT_EQ(channel(pixel_at(dark, dark.width / 2, dark.height / 2), 24), 0);
}

TEST_F(BadgeImageTest, PutsTheNoticeBesideTheDotTowardsTheMiddleOfTheScreen)
{
    const Badge badge{Dot::recording, Notice{"Clip saved (30 s)", false}};
    const BadgeImage alone = render_badge(Badge{Dot::recording, {}}, Corner::top_left, 1);
    const BadgeImage left = render_badge(badge, Corner::top_left, 1);
    const BadgeImage right = render_badge(badge, Corner::top_right, 1);
    EXPECT_GT(left.width, alone.width + 60);
    EXPECT_EQ(left.width, right.width);

    // the red dot is at the left end in a left corner and at the right end in a right corner
    const int middle = left.height / 2;
    EXPECT_GT(channel(pixel_at(left, alone.width / 2, middle), 16), 200);
    EXPECT_LT(channel(pixel_at(left, alone.width / 2, middle), 8), 100);
    EXPECT_GT(channel(pixel_at(right, right.width - alone.width / 2, middle), 16), 200);
    EXPECT_LT(channel(pixel_at(right, right.width - alone.width / 2, middle), 8), 100);
}

TEST_F(BadgeImageTest, DrawsAFailureInAnotherColourAndTextInTheNotice)
{
    const BadgeImage good = render_badge(Badge{Dot::none, Notice{"Clip saved", false}}, Corner::top_left, 1);
    const BadgeImage bad = render_badge(Badge{Dot::none, Notice{"Clip saved", true}}, Corner::top_left, 1);
    // just inside the left end, where there is background and no text
    const std::uint32_t good_pixel = pixel_at(good, 6, good.height / 2);
    const std::uint32_t bad_pixel = pixel_at(bad, 6, bad.height / 2);
    EXPECT_GT(channel(bad_pixel, 16), channel(good_pixel, 16) + 40);

    int white_pixels = 0;
    for (const std::uint32_t pixel : good.pixels) {
        white_pixels += channel(pixel, 16) > 220 && channel(pixel, 8) > 220 && channel(pixel, 0) > 220;
    }
    EXPECT_GT(white_pixels, 20);
}

TEST_F(BadgeImageTest, GrowsWithTheScale)
{
    const Badge badge{Dot::armed, Notice{"Clip saved", false}};
    const BadgeImage normal = render_badge(badge, Corner::top_left, 1);
    const BadgeImage large = render_badge(badge, Corner::top_left, 2);
    EXPECT_NEAR(large.width, normal.width * 2, 6);
    EXPECT_EQ(large.height, normal.height * 2);
}

TEST(BadgeLayoutTest, ScalesWithTheMonitorButNeverBelow1080p)
{
    EXPECT_DOUBLE_EQ(badge_scale(1080), 1.0);
    EXPECT_DOUBLE_EQ(badge_scale(2160), 2.0);
    EXPECT_DOUBLE_EQ(badge_scale(720), 1.0);
}

// a monitor left of the primary one has negative coordinates, which the corners must keep
TEST(BadgeLayoutTest, PlacesTheBadgeInTheChosenCornerOfTheArea)
{
    const ScreenRect area{-1920, 100, 1920, 1040};
    EXPECT_EQ(badge_position(area, Corner::top_left, 100, 30, 1), (ScreenRect{-1904, 116, 100, 30}));
    EXPECT_EQ(badge_position(area, Corner::top_right, 100, 30, 1), (ScreenRect{-116, 116, 100, 30}));
    EXPECT_EQ(badge_position(area, Corner::bottom_left, 100, 30, 1), (ScreenRect{-1904, 1094, 100, 30}));
    EXPECT_EQ(badge_position(area, Corner::bottom_right, 100, 30, 1), (ScreenRect{-116, 1094, 100, 30}));
    EXPECT_EQ(badge_position(area, Corner::top_left, 100, 30, 2), (ScreenRect{-1888, 132, 100, 30}));
}

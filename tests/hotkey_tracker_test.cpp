// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/hotkey_tracker.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <cstdint>
#include <set>

namespace {

using sentiment::platform::HotkeyTracker;
using sentiment::platform::MessageTime;
using sentiment::platform::parse_hotkey;
using sentiment::platform::PressMerger;
using sentiment::platform::PressSource;

// a tracker for ctrl+alt+f10 with a stand-in for what Windows says is down
class HotkeyTrackerTest : public testing::Test {
protected:
    // sends a down event for a key that is then really down
    bool press(std::uint32_t key, std::uint32_t side, MessageTime time)
    {
        down_.insert(side);
        return tracker_.on_key(key, true, time);
    }

    // sends an up event for a key that is then really up
    bool release(std::uint32_t key, std::uint32_t side, MessageTime time)
    {
        down_.erase(side);
        return tracker_.on_key(key, false, time);
    }

    // the keys Windows says are down
    std::set<std::uint32_t> down_;
    HotkeyTracker tracker_{parse_hotkey("ctrl+alt+f10"), [this](std::uint32_t key) { return down_.contains(key); }};
};

TEST_F(HotkeyTrackerTest, SeesEachPressOnce)
{
    EXPECT_FALSE(press(VK_CONTROL, VK_LCONTROL, 0));
    EXPECT_FALSE(press(VK_MENU, VK_RMENU, 50));
    EXPECT_TRUE(press(VK_F10, VK_F10, 100));
    EXPECT_FALSE(release(VK_F10, VK_F10, 150));
    EXPECT_TRUE(press(VK_F10, VK_F10, 200));
}

// guards against: holding the combination saving a clip many times a second
// expected: one press, also when the first repeat comes a full second later (the longest delay)
// how: send the down event again without an up event
TEST_F(HotkeyTrackerTest, IgnoresTheRepeatsOfAHeldKey)
{
    press(VK_CONTROL, VK_LCONTROL, 0);
    press(VK_MENU, VK_LMENU, 0);
    EXPECT_TRUE(press(VK_F10, VK_F10, 100));
    EXPECT_FALSE(press(VK_F10, VK_F10, 1100));
    EXPECT_FALSE(press(VK_F10, VK_F10, 1130));
}

TEST_F(HotkeyTrackerTest, NeedsExactlyItsModifiersAndItsKey)
{
    press(VK_CONTROL, VK_LCONTROL, 0);
    EXPECT_FALSE(press(VK_F10, VK_F10, 10));
    release(VK_F10, VK_F10, 20);

    press(VK_MENU, VK_LMENU, 30);
    EXPECT_FALSE(press(VK_F9, VK_F9, 40));

    press(VK_SHIFT, VK_LSHIFT, 50);
    EXPECT_FALSE(press(VK_F10, VK_F10, 60));
    release(VK_F10, VK_F10, 70);
    release(VK_SHIFT, VK_LSHIFT, 80);

    press(VK_LWIN, VK_LWIN, 90);
    EXPECT_FALSE(press(VK_F10, VK_F10, 100));
    release(VK_F10, VK_F10, 110);
    release(VK_LWIN, VK_LWIN, 120);

    EXPECT_TRUE(press(VK_F10, VK_F10, 130));
}

TEST_F(HotkeyTrackerTest, SeesATapThatIsOverBeforeItIsHandled)
{
    // Windows already says every key is up
    tracker_.on_key(VK_CONTROL, true, 0);
    tracker_.on_key(VK_MENU, true, 1);
    EXPECT_TRUE(tracker_.on_key(VK_F10, true, 2));
}

TEST_F(HotkeyTrackerTest, CountsModifiersPressedBeforeItCouldSeeThem)
{
    down_ = {VK_LCONTROL, VK_LMENU};
    EXPECT_TRUE(press(VK_F10, VK_F10, 5000));
}

// guards against: a plain F10 saving a clip after Ctrl+Alt+Del, whose up events never arrive, and
// the hotkey staying dead after the key's own up event was missed
// expected: modifiers that Windows says are up don't count, and the next real press does
// how: send down events without up events, then keys much later
TEST_F(HotkeyTrackerTest, RecoversFromMissedUpEvents)
{
    press(VK_CONTROL, VK_LCONTROL, 0);
    press(VK_MENU, VK_LMENU, 0);
    EXPECT_TRUE(press(VK_F10, VK_F10, 100));

    down_.clear();
    EXPECT_FALSE(press(VK_F10, VK_F10, 10000));
    release(VK_F10, VK_F10, 10100);

    press(VK_CONTROL, VK_LCONTROL, 20000);
    press(VK_MENU, VK_LMENU, 20000);
    EXPECT_TRUE(press(VK_F10, VK_F10, 20100));
    // no up event for F10
    EXPECT_TRUE(press(VK_F10, VK_F10, 30000));
}

// guards against: two clips for one press wherever both sources work, which is almost everywhere
// expected: the second report of a press is not new, whichever source comes first, also when
// several presses of one source are handled before the other's
// how: report presses in each order
TEST(PressMergerTest, CountsAPressReportedTwiceOnce)
{
    PressMerger merger;
    EXPECT_TRUE(merger.is_new_press(PressSource::registered_hotkey, 1000));
    EXPECT_FALSE(merger.is_new_press(PressSource::raw_input, 1000));

    EXPECT_TRUE(merger.is_new_press(PressSource::raw_input, 1050));
    EXPECT_FALSE(merger.is_new_press(PressSource::registered_hotkey, 1040));

    EXPECT_TRUE(merger.is_new_press(PressSource::registered_hotkey, 1100));
    EXPECT_TRUE(merger.is_new_press(PressSource::registered_hotkey, 1200));
    EXPECT_FALSE(merger.is_new_press(PressSource::raw_input, 1100));
    EXPECT_FALSE(merger.is_new_press(PressSource::raw_input, 1200));
}

TEST(PressMergerTest, CountsEveryPressWhenOnlyOneSourceWorks)
{
    PressMerger merger;
    EXPECT_TRUE(merger.is_new_press(PressSource::raw_input, 1000));
    EXPECT_TRUE(merger.is_new_press(PressSource::raw_input, 1100));
    // the other source works again, for a later press
    EXPECT_TRUE(merger.is_new_press(PressSource::registered_hotkey, 5000));
    EXPECT_FALSE(merger.is_new_press(PressSource::raw_input, 5000));
}

TEST(PressMergerTest, WorksWhenTheTimeStartsOver)
{
    PressMerger merger;
    EXPECT_TRUE(merger.is_new_press(PressSource::registered_hotkey, 0xFFFFFFFF));
    EXPECT_FALSE(merger.is_new_press(PressSource::raw_input, 3));
}

} // namespace

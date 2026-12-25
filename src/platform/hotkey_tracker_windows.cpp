// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/hotkey_tracker.hpp"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>

namespace sentiment::platform {

namespace {

// how long a modifier's down event counts by itself, for a tap so quick that the keys are up again
// before the event is handled
constexpr MessageTime kQuickTap = 1000;

// a held key repeats at least this often (Windows waits up to a second before the first repeat),
// so a down event after a longer gap is a new press whose up event was missed
constexpr MessageTime kLongestRepeatGap = 2000;

// how far apart the two reports of one press can be
constexpr MessageTime kSamePress = 250;

// a modifier, the virtual-key codes of its events and those that say whether it is down
struct Modifier {
    std::uint32_t flag;
    std::uint32_t either;
    std::uint32_t left;
    std::uint32_t right;
};

constexpr Modifier kModifiers[] = {
    {Hotkey::kAlt, VK_MENU, VK_LMENU, VK_RMENU},
    {Hotkey::kControl, VK_CONTROL, VK_LCONTROL, VK_RCONTROL},
    {Hotkey::kShift, VK_SHIFT, VK_LSHIFT, VK_RSHIFT},
    // the Windows keys have no code for either of them
    {Hotkey::kWindows, VK_LWIN, VK_LWIN, VK_RWIN},
};

} // namespace

// starts with nothing held; a modifier that already is counts through key_is_down
HotkeyTracker::HotkeyTracker(const Hotkey& hotkey, KeyIsDown key_is_down)
    : hotkey_{hotkey}
    , key_is_down_{std::move(key_is_down)}
{
}

// modifiers are only noted; the combination's key decides
bool HotkeyTracker::on_key(std::uint32_t key, bool down, MessageTime time)
{
    for (std::size_t i = 0; i < std::size(kModifiers); ++i) {
        const Modifier& modifier = kModifiers[i];
        if (key == modifier.either || key == modifier.left || key == modifier.right) {
            modifier_down_[i] = down ? std::optional{time} : std::nullopt;
            return false;
        }
    }
    if (key != hotkey_.key) {
        return false;
    }
    if (!down) {
        key_down_.reset();
        return false;
    }
    const bool repeat = key_down_ && time - *key_down_ <= kLongestRepeatGap;
    key_down_ = time;
    return !repeat && held_modifiers(time) == hotkey_.modifiers;
}

// an up event can be missed (Windows sends none while it shows its own secure screen), so an old
// down event isn't enough: Windows has to agree that the key is still down
std::uint32_t HotkeyTracker::held_modifiers(MessageTime time) const
{
    std::uint32_t held = 0;
    for (std::size_t i = 0; i < std::size(kModifiers); ++i) {
        const Modifier& modifier = kModifiers[i];
        const bool just_pressed = modifier_down_[i] && time - *modifier_down_[i] <= kQuickTap;
        if (just_pressed || key_is_down_(modifier.left) || key_is_down_(modifier.right)) {
            held |= modifier.flag;
        }
    }
    return held;
}

// a source that reports a press while the other is ahead is catching up. a report left unmatched
// for longer than kSamePress was never going to be matched: that source missed the press
bool PressMerger::is_new_press(PressSource source, MessageTime time)
{
    // signed, since the two sources' times can be slightly out of order
    const auto apart = static_cast<std::int32_t>(time - last_);
    const auto limit = static_cast<std::int32_t>(kSamePress);
    if (apart > limit || apart < -limit) {
        unmatched_ = 0;
    }
    if (unmatched_ > 0 && source != ahead_) {
        --unmatched_;
        return false;
    }
    ahead_ = source;
    ++unmatched_;
    last_ = time;
    return true;
}

} // namespace sentiment::platform

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "platform/hotkey.hpp"

#include <cstdint>
#include <functional>
#include <optional>

namespace sentiment::platform {

// a time in milliseconds as Windows stamps messages with it. it starts over after 49 days, so only
// the difference between two of them means anything
using MessageTime = std::uint32_t;

// recognizes one combination in the keyboard's raw key events. it remembers only whether the
// combination's own key and the modifiers are down, never what else is typed. not thread safe
class HotkeyTracker {
public:
    // whether Windows says the key with this virtual-key code is down right now
    using KeyIsDown = std::function<bool(std::uint32_t key)>;

    HotkeyTracker(const Hotkey& hotkey, KeyIsDown key_is_down);

    // takes one key event and returns whether it presses the combination: its key goes down while
    // exactly its modifiers are held. the repeats of a held key are not presses
    bool on_key(std::uint32_t key, bool down, MessageTime time);

private:
    // the modifier flags that are held at this time
    std::uint32_t held_modifiers(MessageTime time) const;

    Hotkey hotkey_;
    KeyIsDown key_is_down_;
    // when each modifier (alt, ctrl, shift, win) went down, or nothing once it is up
    std::optional<MessageTime> modifier_down_[4];
    // the last down event of the combination's key, repeats included, or nothing once it is up
    std::optional<MessageTime> key_down_;
};

// the two ways a press of the combination is noticed
enum class PressSource { registered_hotkey, raw_input };

// counts a press once when both sources report it, in whichever order. not thread safe
class PressMerger {
public:
    // takes a report and returns whether it is a new press, not the other source's second report
    // of one already counted
    bool is_new_press(PressSource source, MessageTime time);

private:
    // which source is ahead, how many of its presses the other hasn't reported, and its last one
    PressSource ahead_ = PressSource::registered_hotkey;
    int unmatched_ = 0;
    MessageTime last_ = 0;
};

} // namespace sentiment::platform

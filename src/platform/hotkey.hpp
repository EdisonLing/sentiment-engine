// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace sentiment::platform {

// a key combination: modifier keys held together with one other key
struct Hotkey {
    // which modifiers must be held
    static constexpr std::uint32_t kAlt = 1;
    static constexpr std::uint32_t kControl = 2;
    static constexpr std::uint32_t kShift = 4;
    static constexpr std::uint32_t kWindows = 8;

    // the kAlt, kControl, kShift and kWindows flags that are held
    std::uint32_t modifiers = 0;
    // the key, as a Windows virtual-key code
    std::uint32_t key = 0;

    bool operator==(const Hotkey&) const = default;
};

// reads text like "ctrl+alt+f10": one or more modifiers (ctrl or control, alt, shift, win) and one
// key (a letter, a digit, f1 to f24, or space, enter, tab, escape, insert, delete, home, end,
// pageup, pagedown, up, down, left, right, printscreen), joined by + in any order and case, with
// spaces allowed around the +. a combination needs a modifier, since a hotkey on a plain key would
// take that key from every program. throws std::invalid_argument whose message says what is wrong
Hotkey parse_hotkey(std::string_view text);

// a hotkey that works whichever program has the focus. it runs a function on its own thread each
// time the combination is pressed. it also reads the keyboard's raw input, since a game can turn
// registered hotkeys off while it has the focus; a process has only one keyboard registration, so
// while there are several of these only the newest reads it
class GlobalHotkey {
public:
    // registers the combination with Windows and starts watching for it. throws std::runtime_error
    // if Windows refuses, e.g. because another program already uses the combination; the message
    // says so. on_pressed must return quickly (it blocks the next press); a function that throws is
    // ignored
    GlobalHotkey(const Hotkey& hotkey, std::function<void()> on_pressed);

    // unregisters the combination, stops reading the keyboard and ends the thread
    ~GlobalHotkey();

    GlobalHotkey(const GlobalHotkey&) = delete;
    GlobalHotkey& operator=(const GlobalHotkey&) = delete;

private:
    // the thread: registers the hotkey (a registration belongs to the thread that made it), tells
    // the constructor how that went, then handles key presses until asked to end
    void run(const Hotkey& hotkey);

    // runs the function; one that throws is ignored
    void press();

    std::function<void()> on_pressed_;
    // how the registration went, once the thread knows
    std::mutex mutex_;
    std::condition_variable registered_;
    bool done_ = false;
    std::string error_;
    // the thread's id, so the destructor can send it the quit message
    unsigned long thread_id_ = 0;
    std::thread thread_;
};

} // namespace sentiment::platform

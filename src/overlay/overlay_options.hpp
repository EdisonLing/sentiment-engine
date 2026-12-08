// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace sentiment::overlay {

// which corner of the monitor the indicator sits in
enum class Corner {
    top_left,
    top_right,
    bottom_left,
    bottom_right,
};

// how the overlay looks and where it goes, from its command line
struct OverlayOptions {
    Corner corner = Corner::top_left;
    // which monitor, counted from 0 in Windows's list (the recorded monitor is the default)
    std::size_t monitor = 0;
    bool primary_monitor = true;
    // false draws the indicator only while recording and for notices
    bool show_idle_dot = true;
    // lines around the screen when clipping starts, when the engine goes and when the recorded
    // display changes. off by default, and off means none of that code runs: no windows, no timer
    bool border_animation = false;
    // false keeps everything the overlay draws out of screen captures, clips and recordings
    bool capturable = false;
};

// the command line is wrong: what() says how, and the usage text follows it
class OptionsError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// what to type for each option, for the message after a mistake and for --help
std::string overlay_usage();

// reads the arguments after the program name: --corner top-left|top-right|bottom-left|bottom-right,
// --monitor <number> (otherwise the primary one), --quiet (no indicator unless recording), --start-animation off|border (default off), --capturable (shown in clips and recordings). throws
// OptionsError for anything else, a missing value or a number out of range
OverlayOptions parse_overlay_options(const std::vector<std::string>& arguments);

} // namespace sentiment::overlay

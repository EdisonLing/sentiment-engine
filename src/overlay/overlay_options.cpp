// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/overlay_options.hpp"

#include <charconv>
#include <string>
#include <string_view>

namespace sentiment::overlay {

namespace {

// the most monitors Windows could list
constexpr std::size_t kMaxMonitor = 63;

// the corner a word names
Corner parse_corner(std::string_view word)
{
    if (word == "top-left") {
        return Corner::top_left;
    }
    if (word == "top-right") {
        return Corner::top_right;
    }
    if (word == "bottom-left") {
        return Corner::bottom_left;
    }
    if (word == "bottom-right") {
        return Corner::bottom_right;
    }
    throw OptionsError{"--corner must be top-left, top-right, bottom-left or bottom-right, not \"" +
                       std::string{word} + "\""};
}

// the monitor number a word spells, 0 to the most Windows lists
std::size_t parse_monitor(std::string_view word)
{
    std::size_t number = 0;
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), number);
    if (word.empty() || error != std::errc{} || end != word.data() + word.size() || number > kMaxMonitor) {
        throw OptionsError{"--monitor must be a number from 0 to " + std::to_string(kMaxMonitor) + ", not \"" +
                           std::string{word} + "\""};
    }
    return number;
}

} // namespace

// one line per option
std::string overlay_usage()
{
    return "usage: sentiment-overlay [--corner top-left|top-right|bottom-left|bottom-right]\n"
           "                         [--monitor <number>] [--quiet] [--start-animation off|border]\n"
           "                         [--capturable]\n"
           "  --corner   where on the monitor the indicator sits (default top-left)\n"
           "  --monitor  which monitor, counted from 0 (default: the one being recorded)\n"
           "  --quiet    show the indicator only while recording and for notices\n"
           "  --start-animation  border draws lines around the screen when the engine starts (default off)\n"
           "  --capturable  show the overlay in clips, recordings and screenshots (default: hidden from them)\n";
}

// each option is read in turn; a value is the argument after it
OverlayOptions parse_overlay_options(const std::vector<std::string>& arguments)
{
    OverlayOptions options;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--quiet") {
            options.show_idle_dot = false;
        } else if (argument == "--capturable") {
            options.capturable = true;
        } else if (argument == "--corner" || argument == "--monitor" || argument == "--start-animation") {
            if (i + 1 >= arguments.size()) {
                throw OptionsError{argument + " needs a value"};
            }
            const std::string& value = arguments[++i];
            if (argument == "--corner") {
                options.corner = parse_corner(value);
            } else if (argument == "--start-animation") {
                if (value != "off" && value != "border") {
                    throw OptionsError{"--start-animation must be off or border, not \"" + value + "\""};
                }
                options.border_animation = value == "border";
            } else {
                options.monitor = parse_monitor(value);
                options.primary_monitor = false;
            }
        } else {
            throw OptionsError{"unknown option \"" + argument + "\""};
        }
    }
    return options;
}

} // namespace sentiment::overlay

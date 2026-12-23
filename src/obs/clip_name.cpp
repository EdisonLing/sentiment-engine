// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/clip_name.hpp"

#include <cstddef>

namespace sentiment::obs {

namespace {

// long enough for any title, short enough to leave room for the folder
constexpr std::size_t kMaxNameBytes = 80;

// marks that publishers put behind a name, which nobody searches for
constexpr std::string_view kMarks[] = {"\xE2\x84\xA2", "\xC2\xAE", "\xC2\xA9", "(TM)", "(tm)", "(R)", "(r)"};

// whether the character parts words or can't be in a file name. "%" would be read by libobs, and
// "_" is what the pattern puts between its parts
bool separates(char c)
{
    return static_cast<unsigned char>(c) <= ' ' || std::string_view{"<>:\"/\\|?*%_-\x7F"}.find(c) != std::string_view::npos;
}

} // namespace

// every run of separators becomes one hyphen, and none is left at the ends
std::string clip_name_format(std::string_view app_name)
{
    std::string name;
    bool gap = false;
    while (!app_name.empty()) {
        std::size_t mark = 0;
        for (const std::string_view candidate : kMarks) {
            if (app_name.starts_with(candidate)) {
                mark = candidate.size();
            }
        }
        const char c = app_name.front();
        app_name.remove_prefix(mark != 0 ? mark : 1);
        if (mark != 0 || separates(c)) {
            gap = true;
            continue;
        }
        if (gap && !name.empty()) {
            name += '-';
        }
        gap = false;
        name += c;
    }
    if (name.size() > kMaxNameBytes) {
        // cut before a whole character: the bytes after a character's first are 10xxxxxx
        std::size_t end = kMaxNameBytes;
        while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xC0) == 0x80) {
            --end;
        }
        name.resize(end);
    }
    while (!name.empty() && (name.back() == '-' || name.back() == '.')) {
        name.pop_back();
    }
    return (name.empty() ? "Desktop" : name) + "__%CCYY-%MM-%DD__%hh-%mm-%ss";
}

} // namespace sentiment::obs

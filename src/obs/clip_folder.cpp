// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/clip_folder.hpp"

#include "obs/mp4_duration.hpp"

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace sentiment::obs {

namespace {

// a file that may be returned, before its length is read
struct Candidate {
    std::filesystem::path path;
    std::filesystem::file_time_type written;
};

// whether the file is one the engine makes for a clip, in any case
bool is_clip(const std::filesystem::path& file)
{
    std::wstring extension = file.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return std::towlower(c); });
    return extension == L".mp4" || extension == L".m4a";
}

} // namespace

// a file that goes away or can't be asked about while listing is left out, so one can't hide the rest
core::ClipPage list_clips(const std::filesystem::path& folder, std::size_t limit, std::size_t offset)
{
    std::vector<Candidate> found;
    std::error_code error;
    if (!std::filesystem::exists(folder, error)) {
        return {};
    }
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{folder}) {
        if (!is_clip(entry.path()) || !entry.is_regular_file(error)) {
            continue;
        }
        const auto written = entry.last_write_time(error);
        if (!error) {
            found.push_back({entry.path(), written});
        }
    }
    // the path decides between clips of the same time, so pages never overlap
    std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
        return a.written != b.written ? a.written > b.written : a.path < b.path;
    });

    core::ClipPage page;
    page.total = found.size();
    for (std::size_t i = std::min(offset, found.size()); i < found.size() && page.clips.size() < limit; ++i) {
        page.clips.push_back({found[i].path, read_mp4_duration(found[i].path).value_or(std::chrono::milliseconds{0}),
                              std::chrono::clock_cast<std::chrono::system_clock>(found[i].written)});
    }
    return page;
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/mp4_duration.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace sentiment::obs {

namespace {

// the header of one box: its type, where its content starts and where it ends
struct Box {
    std::string type;
    std::uint64_t content = 0;
    std::uint64_t end = 0;
};

// reads a big-endian unsigned number of the given size (up to 8 bytes) from the file
bool read_number(std::ifstream& file, int size, std::uint64_t& value)
{
    unsigned char bytes[8] = {};
    file.read(reinterpret_cast<char*>(bytes), size);
    if (file.gcount() != size) {
        return false;
    }
    value = 0;
    for (int i = 0; i < size; ++i) {
        value = (value << 8) | bytes[i];
    }
    return true;
}

// reads the box header at the position; limit is where the enclosing box (or file) ends. false if
// the header doesn't fit or the box claims to run past the limit
bool read_box(std::ifstream& file, std::uint64_t limit, Box& box)
{
    const std::uint64_t start = static_cast<std::uint64_t>(file.tellg());
    std::uint64_t size = 0;
    char type[4] = {};
    if (!read_number(file, 4, size)) {
        return false;
    }
    file.read(type, sizeof(type));
    if (file.gcount() != 4) {
        return false;
    }
    std::uint64_t header = 8;
    if (size == 1) {
        // the real size follows the type, in 8 bytes
        if (!read_number(file, 8, size)) {
            return false;
        }
        header = 16;
    } else if (size == 0) {
        // the box runs to the end of the file
        size = limit - start;
    }
    // not start + size, which a huge size makes small again: the search would then go back and never end
    if (size < header || size > limit - start) {
        return false;
    }
    box = Box{std::string{type, 4}, start + header, start + size};
    return true;
}

// finds the first box of the type among the boxes between the positions, leaving the file at its
// content. false if there is none
bool find_box(std::ifstream& file, std::uint64_t from, std::uint64_t to, const char* type, Box& found)
{
    std::uint64_t position = from;
    while (position < to) {
        file.clear();
        file.seekg(static_cast<std::streamoff>(position));
        Box box;
        if (!read_box(file, to, box)) {
            return false;
        }
        if (box.type == type) {
            file.clear();
            file.seekg(static_cast<std::streamoff>(box.content));
            found = box;
            return true;
        }
        position = box.end;
    }
    return false;
}

} // namespace

// walks the top-level boxes to moov and then its children to mvhd, so only a few headers are read
// however large the file is
std::optional<std::chrono::milliseconds> read_mp4_duration(const std::filesystem::path& path)
{
    std::error_code error;
    const std::uint64_t file_size = std::filesystem::file_size(path, error);
    std::ifstream file{path, std::ios::binary};
    if (error || !file) {
        return std::nullopt;
    }

    Box moov;
    Box mvhd;
    if (!find_box(file, 0, file_size, "moov", moov) || !find_box(file, moov.content, moov.end, "mvhd", mvhd)) {
        return std::nullopt;
    }

    // version (1 byte) and flags (3 bytes), then creation and modification times, the timescale
    // and the duration: 4 bytes each in version 0, 8 bytes for the times and the duration in
    // version 1
    std::uint64_t version_and_flags = 0;
    if (!read_number(file, 4, version_and_flags)) {
        return std::nullopt;
    }
    const bool wide = (version_and_flags >> 24) == 1;
    std::uint64_t ignored = 0;
    std::uint64_t timescale = 0;
    std::uint64_t duration = 0;
    const int time_size = wide ? 8 : 4;
    if (!read_number(file, time_size, ignored) || !read_number(file, time_size, ignored) ||
        !read_number(file, 4, timescale) || !read_number(file, time_size, duration)) {
        return std::nullopt;
    }
    // a duration of all ones means that the length is unknown
    const std::uint64_t unknown = wide ? ~std::uint64_t{0} : 0xFFFFFFFFu;
    if (timescale == 0 || duration == unknown || duration == 0) {
        return std::nullopt;
    }
    return std::chrono::milliseconds{static_cast<std::int64_t>(duration * 1000 / timescale)};
}

} // namespace sentiment::obs

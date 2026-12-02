// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace sentiment::test {

// a big-endian number of the given size in bytes, as MP4 stores them
inline std::string big_endian(std::uint64_t value, int size)
{
    std::string bytes;
    for (int i = size - 1; i >= 0; --i) {
        bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
    return bytes;
}

// an MP4 box with the type and content
inline std::string mp4_box(const std::string& type, const std::string& content)
{
    return big_endian(8 + content.size(), 4) + type + content;
}

// the ftyp box every MP4 starts with
inline std::string file_type_box()
{
    return mp4_box("ftyp", std::string{"isom\0\0\2\0isom", 12});
}

// a movie header box (mvhd) that says the movie lasts duration units of 1/timescale seconds, in
// version 0 (32-bit times) or version 1 (64-bit times)
inline std::string movie_header(int version, std::uint32_t timescale, std::uint64_t duration)
{
    const int time_size = version == 1 ? 8 : 4;
    std::string content = big_endian(static_cast<std::uint64_t>(version) << 24, 4);
    content += big_endian(0, time_size) + big_endian(0, time_size);
    content += big_endian(timescale, 4) + big_endian(duration, time_size);
    // the rest of the header (rate, volume, matrix, next track) isn't read
    content += std::string(80, '\0');
    return mp4_box("mvhd", content);
}

// writes the bytes to the file
inline void write_file(const std::filesystem::path& path, const std::string& bytes)
{
    std::ofstream{path, std::ios::binary}.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// writes a small MP4 (ftyp, then mdat, then moov holding a movie header, the order of a plain
// file) that says it lasts duration units of 1/timescale seconds
inline void write_test_mp4(const std::filesystem::path& path, std::uint32_t timescale, std::uint64_t duration,
                           int version = 0)
{
    write_file(path, file_type_box() + mp4_box("mdat", std::string(1000, 'x')) +
                         mp4_box("moov", movie_header(version, timescale, duration)));
}

} // namespace sentiment::test

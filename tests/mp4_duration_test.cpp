// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/mp4_duration.hpp"

#include "temp_directory.hpp"
#include "test_mp4.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <string>

namespace {

using namespace std::chrono_literals;
using sentiment::obs::read_mp4_duration;
using sentiment::test::big_endian;
using sentiment::test::file_type_box;
using sentiment::test::movie_header;
using sentiment::test::mp4_box;
using sentiment::test::TempDirectory;
using sentiment::test::write_file;
using sentiment::test::write_test_mp4;

TEST(Mp4DurationTest, ReadsTheLengthOfAVersion0Header)
{
    TempDirectory directory;
    write_test_mp4(directory.path() / "a.mp4", 1000, 30500);
    EXPECT_EQ(read_mp4_duration(directory.path() / "a.mp4"), 30500ms);

    // a timescale that isn't 1000: 18000 units of 1/600 s
    write_test_mp4(directory.path() / "b.mp4", 600, 18000);
    EXPECT_EQ(read_mp4_duration(directory.path() / "b.mp4"), 30000ms);
}

TEST(Mp4DurationTest, ReadsTheLengthOfAVersion1Header)
{
    TempDirectory directory;
    write_test_mp4(directory.path() / "a.mp4", 90000, 5ull * 90000, 1);
    EXPECT_EQ(read_mp4_duration(directory.path() / "a.mp4"), 5000ms);
}

// guards against: reading only the start of the file, or mistaking a box's size, so a clip whose
// moov comes after a large mdat (or after a box with a 64-bit size) has no length
// expected: the length is found wherever moov is, and moov before mdat works too
// how: moov after an mdat with a 64-bit size, moov that itself has a 64-bit size, and moov before
// the mdat
TEST(Mp4DurationTest, FindsMoovAfterOrBeforeTheMediaData)
{
    TempDirectory directory;
    const std::string media(5000, 'x');
    const std::string wide_mdat = big_endian(1, 4) + "mdat" + big_endian(16 + media.size(), 8) + media;
    const std::string moov = mp4_box("moov", mp4_box("udta", "padding") + movie_header(0, 1000, 12345));

    write_file(directory.path() / "after.mp4", file_type_box() + wide_mdat + moov);
    EXPECT_EQ(read_mp4_duration(directory.path() / "after.mp4"), 12345ms);

    const std::string moov_content = mp4_box("udta", "padding") + movie_header(0, 1000, 12345);
    const std::string wide_moov = big_endian(1, 4) + "moov" + big_endian(16 + moov_content.size(), 8) + moov_content;
    write_file(directory.path() / "wide.mp4", file_type_box() + wide_mdat + wide_moov);
    EXPECT_EQ(read_mp4_duration(directory.path() / "wide.mp4"), 12345ms);

    write_file(directory.path() / "before.mp4", file_type_box() + moov + mp4_box("mdat", media));
    EXPECT_EQ(read_mp4_duration(directory.path() / "before.mp4"), 12345ms);
}

// guards against: crashing on, or inventing a length for, a file that isn't a finished MP4
// expected: nothing for each of these
// how: a missing file, an empty one, text, a file cut off inside a box, one with no moov, a box
// that claims to run past the end, no movie header, and a header with a zero timescale, a zero or
// an "unknown" (all ones) duration
TEST(Mp4DurationTest, ReturnsNothingWhenThereIsNoUsableLength)
{
    TempDirectory directory;
    const auto path = directory.path() / "bad.mp4";
    const std::string good = file_type_box() + mp4_box("mdat", "xx") + mp4_box("moov", movie_header(0, 1000, 5000));

    EXPECT_FALSE(read_mp4_duration(directory.path() / "missing.mp4"));

    write_file(path, "");
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, "this is not an mp4 file at all");
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, good.substr(0, good.size() - 30));
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + mp4_box("mdat", "xx"));
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + big_endian(5000, 4) + "moov" + "short");
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + mp4_box("moov", mp4_box("udta", "padding")));
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + mp4_box("moov", movie_header(0, 0, 5000)));
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + mp4_box("moov", movie_header(0, 1000, 0)));
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + mp4_box("moov", movie_header(0, 1000, 0xFFFFFFFFu)));
    EXPECT_FALSE(read_mp4_duration(path));
    write_file(path, file_type_box() + mp4_box("moov", movie_header(1, 1000, ~0ull)));
    EXPECT_FALSE(read_mp4_duration(path));
}

// guards against: a damaged file that keeps the search for its length going for ever, and with it
// every later clip and command that waits for the same thread
// expected: nothing, at once
// how: a box with a 64-bit size so large that its end, counted in 64 bits, is the start of the file.
// without the check the search goes round in a circle, and the test runs into its time limit
TEST(Mp4DurationTest, GivesUpOnABoxThatSeemsToEndBeforeItBegins)
{
    TempDirectory directory;
    const auto path = directory.path() / "bad.mp4";
    const std::uint64_t back_to_the_start = std::uint64_t{0} - file_type_box().size();
    write_file(path, file_type_box() + big_endian(1, 4) + "mdat" + big_endian(back_to_the_start, 8) +
                         mp4_box("moov", movie_header(0, 1000, 5000)));
    EXPECT_FALSE(read_mp4_duration(path));
}

} // namespace

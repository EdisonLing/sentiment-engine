// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/recording_path.hpp"

#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <ctime>
#include <fstream>

using sentiment::obs::unique_recording_path;
using sentiment::test::TempDirectory;

namespace {

// 2026-12-02 14:05:09
std::tm sample_time()
{
    std::tm time{};
    time.tm_year = 2026 - 1900;
    time.tm_mon = 11;
    time.tm_mday = 2;
    time.tm_hour = 14;
    time.tm_min = 5;
    time.tm_sec = 9;
    return time;
}

// creates an empty file
void touch(const std::filesystem::path& path)
{
    std::ofstream{path};
}

} // namespace

TEST(RecordingPathTest, NamesTheFileAfterTheTime)
{
    const TempDirectory directory;
    EXPECT_EQ(unique_recording_path(directory.path(), sample_time()), directory.path() / "2026-12-02 14-05-09.mp4");
}

TEST(RecordingPathTest, CreatesTheDirectoryWhenMissing)
{
    const TempDirectory directory;
    const std::filesystem::path nested = directory.path() / "videos" / "recordings";
    const std::filesystem::path path = unique_recording_path(nested, sample_time());
    EXPECT_TRUE(std::filesystem::is_directory(nested));
    EXPECT_EQ(path.parent_path(), nested);
}

// guards against: a recording started in the same second as another overwriting its file, which
// loses the earlier recording
// expected: each name that is taken gets the next number, and the free name is used again once the
// file is gone
// how: create the files the names point at, and ask again each time
TEST(RecordingPathTest, AddsANumberWhenTheFileExists)
{
    const TempDirectory directory;
    const std::filesystem::path first = unique_recording_path(directory.path(), sample_time());
    touch(first);
    const std::filesystem::path second = unique_recording_path(directory.path(), sample_time());
    EXPECT_EQ(second, directory.path() / "2026-12-02 14-05-09 (2).mp4");
    touch(second);
    EXPECT_EQ(unique_recording_path(directory.path(), sample_time()), directory.path() / "2026-12-02 14-05-09 (3).mp4");

    std::filesystem::remove(first);
    EXPECT_EQ(unique_recording_path(directory.path(), sample_time()), first);
}

TEST(RecordingPathTest, ThrowsWhenTheDirectoryCantBeCreated)
{
    const TempDirectory directory;
    const std::filesystem::path file = directory.path() / "a file";
    touch(file);
    EXPECT_THROW(unique_recording_path(file / "inside", sample_time()), std::filesystem::filesystem_error);
}

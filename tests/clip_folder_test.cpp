// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/clip_folder.hpp"
#include "temp_directory.hpp"
#include "test_mp4.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::obs::list_clips;

// a folder of clips
class ClipFolderTest : public ::testing::Test {
protected:
    // makes a file written this long ago
    std::filesystem::path add(const std::string& name, std::chrono::seconds age)
    {
        const std::filesystem::path path = directory_.path() / name;
        std::ofstream{path} << "not a video";
        std::filesystem::last_write_time(path, now_ - age);
        return path;
    }

    // the file names of a page, in its order
    static std::vector<std::string> names(const sentiment::core::ClipPage& page)
    {
        std::vector<std::string> names;
        for (const auto& clip : page.clips) {
            names.push_back(clip.path.filename().string());
        }
        return names;
    }

    sentiment::test::TempDirectory directory_;
    const std::filesystem::file_time_type now_ = std::filesystem::file_time_type::clock::now();
};

} // namespace

// guards against: an app showing files that aren't clips, clips in a jumbled order, or a page that
// repeats or skips one
// expected: only .mp4 and .m4a files of the folder itself, newest first and by name when equally
// old; pages follow each other, and total counts all of them
// how: a folder with clips of known ages, another file and a subfolder
TEST_F(ClipFolderTest, ListsTheClipsNewestFirstInPages)
{
    add("old.mp4", 300s);
    add("b.mp4", 100s);
    add("a.MP4", 100s);
    add("sound.m4a", 10s);
    add("sound.m4a.part", 5s);
    add("notes.txt", 5s);
    std::filesystem::create_directory(directory_.path() / "folder.mp4");

    const auto all = list_clips(directory_.path(), 100, 0);
    EXPECT_EQ(names(all), (std::vector<std::string>{"sound.m4a", "a.MP4", "b.mp4", "old.mp4"}));
    EXPECT_EQ(all.total, 4u);

    const auto page = list_clips(directory_.path(), 2, 1);
    EXPECT_EQ(names(page), (std::vector<std::string>{"a.MP4", "b.mp4"}));
    EXPECT_EQ(page.total, 4u);

    const auto past = list_clips(directory_.path(), 2, 9);
    EXPECT_TRUE(past.clips.empty());
    EXPECT_EQ(past.total, 4u);
}

TEST_F(ClipFolderTest, GivesTheLengthFromTheFileAndWhenItWasSaved)
{
    add("broken.mp4", 60s);
    const std::filesystem::path clip = directory_.path() / "clip.mp4";
    sentiment::test::write_test_mp4(clip, 1000, 7000);

    const auto page = list_clips(directory_.path(), 100, 0);
    ASSERT_EQ(page.clips.size(), 2u);
    EXPECT_EQ(page.clips[0].path, clip);
    EXPECT_EQ(page.clips[0].duration, 7000ms);
    EXPECT_LT(std::chrono::abs(std::chrono::system_clock::now() - page.clips[0].saved_at), 1min);
    EXPECT_EQ(page.clips[1].duration, 0ms);
}

TEST_F(ClipFolderTest, AFolderThatIsNotThereHoldsNoClips)
{
    const auto page = list_clips(directory_.path() / "missing", 100, 0);
    EXPECT_TRUE(page.clips.empty());
    EXPECT_EQ(page.total, 0u);
}

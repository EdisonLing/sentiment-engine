// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/filesystem.hpp"
#include "blocking_reader.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>

using sentiment::platform::local_app_data_dir;
using sentiment::platform::replace_file;
using sentiment::platform::videos_dir;
using sentiment::test::BlockingReader;
using sentiment::test::TempDirectory;

namespace {

// writes text to a file, replacing any previous content
void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream{path, std::ios::binary} << text;
}

// reads a whole file as text
std::string read_text(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, {}};
}

} // namespace

TEST(LocalAppDataDir, IsAnExistingAbsoluteFolder)
{
    const auto dir = local_app_data_dir();
    EXPECT_TRUE(dir.is_absolute()) << dir;
    EXPECT_TRUE(std::filesystem::is_directory(dir)) << dir;
}

// the folder may not exist yet, or have been moved and renamed, so only its shape is checked
TEST(VideosDir, IsAnAbsolutePath)
{
    const std::filesystem::path path = videos_dir();
    EXPECT_TRUE(path.is_absolute());
}

TEST(FileReplacement, MovesFileToNewPath)
{
    const TempDirectory temp;
    write_text(temp.path() / "from", "new");
    replace_file(temp.path() / "from", temp.path() / "to");
    EXPECT_EQ(read_text(temp.path() / "to"), "new");
    EXPECT_FALSE(std::filesystem::exists(temp.path() / "from"));
}

// guards against: a stale file from a crashed run blocking the new one
// expected: an existing destination is replaced, not kept and not an error
// how: create the destination first, then replace it
TEST(FileReplacement, OverwritesExistingFile)
{
    const TempDirectory temp;
    write_text(temp.path() / "to", "old");
    write_text(temp.path() / "from", "new");
    replace_file(temp.path() / "from", temp.path() / "to");
    EXPECT_EQ(read_text(temp.path() / "to"), "new");
}

// guards against: startup failing because a client happened to be reading the file
// expected: the replace waits for a reader that closes shortly and then succeeds
// how: hold the destination open without delete sharing and close it from another thread after 50 ms
TEST(FileReplacement, WaitsForBriefReaderToClose)
{
    const TempDirectory temp;
    write_text(temp.path() / "to", "old");
    write_text(temp.path() / "from", "new");

    BlockingReader reader{temp.path() / "to"};
    ASSERT_TRUE(reader.is_open());
    std::jthread closer{[&reader] {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        reader.close();
    }};

    EXPECT_NO_THROW(replace_file(temp.path() / "from", temp.path() / "to"));
    closer.join();
    EXPECT_EQ(read_text(temp.path() / "to"), "new");
}

// guards against: startup hanging forever behind a reader that never closes
// expected: the retries are bounded and the replace throws
// how: hold the destination open for the whole call
TEST(FileReplacement, GivesUpWhileReaderStaysOpen)
{
    const TempDirectory temp;
    write_text(temp.path() / "to", "old");
    write_text(temp.path() / "from", "new");

    const BlockingReader reader{temp.path() / "to"};
    ASSERT_TRUE(reader.is_open());
    EXPECT_THROW(replace_file(temp.path() / "from", temp.path() / "to"), std::system_error);
}

TEST(FileReplacement, ThrowsWhenSourceIsMissing)
{
    const TempDirectory temp;
    EXPECT_THROW(replace_file(temp.path() / "missing", temp.path() / "to"), std::system_error);
}

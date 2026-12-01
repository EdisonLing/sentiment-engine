// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/discovery.hpp"
#include "platform/filesystem.hpp"
#include "blocking_reader.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using sentiment::ipc::DiscoveryFile;
using sentiment::ipc::DiscoveryInfo;
using sentiment::ipc::read_discovery_file;
using sentiment::test::BlockingReader;
using sentiment::test::TempDirectory;

namespace {

// writes text to a file, replacing any previous content
void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream{path, std::ios::binary} << text;
}

// discovery info with every field set to a non-default value
DiscoveryInfo sample_info()
{
    return DiscoveryInfo{.port = 54321, .token = "abc123", .pid = 4242, .protocol = 1};
}

// counts the entries directly inside a folder
std::ptrdiff_t entry_count(const std::filesystem::path& dir)
{
    return std::distance(std::filesystem::directory_iterator{dir},
                         std::filesystem::directory_iterator{});
}

} // namespace

TEST(DiscoveryFile, WritesInfoThatReadsBack)
{
    const TempDirectory temp;
    const DiscoveryFile file{temp.path() / "engine.json", sample_info()};
    EXPECT_EQ(read_discovery_file(file.path()), sample_info());
}

// guards against: the first run on a machine failing because %LOCALAPPDATA%\Sentiment doesn't exist
// expected: missing parent folders are created
// how: write into nested folders that don't exist yet
TEST(DiscoveryFile, CreatesMissingFolders)
{
    const TempDirectory temp;
    const DiscoveryFile file{temp.path() / "Sentiment" / "nested" / "engine.json", sample_info()};
    EXPECT_EQ(read_discovery_file(file.path()), sample_info());
}

// guards against: a file left by a crashed engine sending clients to a dead port
// expected: a new engine replaces the stale file
// how: put garbage at the path first, then publish
TEST(DiscoveryFile, ReplacesStaleFile)
{
    const TempDirectory temp;
    write_text(temp.path() / "engine.json", "stale");
    const DiscoveryFile file{temp.path() / "engine.json", sample_info()};
    EXPECT_EQ(read_discovery_file(file.path()), sample_info());
}

// guards against: temp files piling up in the user's app data on every start
// expected: only the discovery file remains after publishing
// how: count what is in the folder afterwards
TEST(DiscoveryFile, LeavesNoTempFile)
{
    const TempDirectory temp;
    const DiscoveryFile file{temp.path() / "engine.json", sample_info()};
    EXPECT_EQ(entry_count(temp.path()), 1);
}

// guards against: a failed publish leaving its temp file behind
// expected: the constructor throws and the folder holds only the old file
// how: a reader holds the old file open for the whole call, so the swap gives up
TEST(DiscoveryFile, RemovesTempFileWhenPublishFails)
{
    const TempDirectory temp;
    write_text(temp.path() / "engine.json", "stale");
    const BlockingReader reader{temp.path() / "engine.json"};
    ASSERT_TRUE(reader.is_open());

    EXPECT_THROW(DiscoveryFile(temp.path() / "engine.json", sample_info()), std::exception);
    EXPECT_EQ(entry_count(temp.path()), 1);
}

// guards against: clients finding an engine that already shut down
// expected: the file is gone once the DiscoveryFile is destroyed
// how: publish in a scope, then check the path after leaving it
TEST(DiscoveryFile, RemovesFileOnDestruction)
{
    const TempDirectory temp;
    const auto path = temp.path() / "engine.json";
    {
        const DiscoveryFile file{path, sample_info()};
        ASSERT_TRUE(std::filesystem::exists(path));
    }
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(ReadDiscoveryFile, ThrowsWhenFileIsMissing)
{
    const TempDirectory temp;
    EXPECT_THROW(read_discovery_file(temp.path() / "engine.json"), std::exception);
}

TEST(ReadDiscoveryFile, RejectsMalformedJson)
{
    const TempDirectory temp;
    write_text(temp.path() / "engine.json", "{not json");
    EXPECT_THROW(read_discovery_file(temp.path() / "engine.json"), std::exception);
}

TEST(ReadDiscoveryFile, RejectsMissingField)
{
    const TempDirectory temp;
    write_text(temp.path() / "engine.json", R"({"port": 1, "pid": 2, "protocol": 1})");
    EXPECT_THROW(read_discovery_file(temp.path() / "engine.json"), std::exception);
}

// guards against: a port above 65535 silently wrapping into a different, valid port
// expected: out-of-range numbers are rejected rather than truncated
// how: write port 70000, which would wrap to 4464 if narrowed
TEST(ReadDiscoveryFile, RejectsOutOfRangePort)
{
    const TempDirectory temp;
    write_text(temp.path() / "engine.json",
               R"({"port": 70000, "token": "abc", "pid": 2, "protocol": 1})");
    EXPECT_THROW(read_discovery_file(temp.path() / "engine.json"), std::exception);
}

// guards against: the engine and sentiment-ctl looking in different places, or a dev engine
// overwriting an installed engine's file
// expected: the file sits in %LOCALAPPDATA%\Sentiment, named for this build type
// how: compare against the folder and the name each build type must use
TEST(DefaultDiscoveryPath, IsInLocalAppDataNamedForBuildType)
{
    const auto path = sentiment::ipc::default_discovery_path();
    EXPECT_EQ(path.parent_path(), sentiment::platform::local_app_data_dir() / "Sentiment");
#ifdef SENTIMENT_DEV_BUILD
    EXPECT_EQ(path.filename(), "engine-dev.json");
#else
    EXPECT_EQ(path.filename(), "engine.json");
#endif
}

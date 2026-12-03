// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/program_log.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using sentiment::platform::ProgramLog;

// the whole file as text
std::string contents(const std::filesystem::path& path)
{
    std::ifstream file{path};
    return std::string{std::istreambuf_iterator<char>{file}, {}};
}

// the names of the files in a folder, sorted
std::vector<std::string> files_in(const std::filesystem::path& directory)
{
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator{directory}) {
        names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

// a console that refuses everything, like the streams of a program with no console
class BrokenConsole : public std::streambuf {
protected:
    int_type overflow(int_type) override { return traits_type::eof(); }
    std::streamsize xsputn(const char*, std::streamsize) override { return 0; }
    int sync() override { return -1; }
};

// where a stream writes now. a string stream's own rdbuf() always names its string buffer, even
// after the stream has been pointed elsewhere
std::streambuf* target_of(std::ostream& stream)
{
    return stream.rdbuf();
}

} // namespace

TEST(ProgramLogTest, CopiesBothStreamsToTheConsoleAndATimedFile)
{
    const sentiment::test::TempDirectory directory;
    std::ostringstream out;
    std::ostringstream err;
    std::filesystem::path path;
    {
        const ProgramLog log{directory.path() / "logs", "engine", out, err};
        path = log.path();
        out << "started " << 42 << std::endl;
        err << "something failed\n";
    }
    EXPECT_EQ(out.str(), "started 42\n");
    EXPECT_EQ(err.str(), "something failed\n");

    const std::string time = R"(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} )";
    EXPECT_TRUE(std::regex_match(contents(path), std::regex{time + "started 42\n" + time + "something failed\n"}))
        << contents(path);
    EXPECT_TRUE(std::regex_match(path.filename().string(), std::regex{R"(engine-\d{8}-\d{6}-\d+\.log)"}));
}

TEST(ProgramLogTest, GivesTheStreamsBackWhenItEnds)
{
    const sentiment::test::TempDirectory directory;
    std::ostringstream out;
    std::ostringstream err;
    std::filesystem::path path;
    std::streambuf* const original = target_of(out);
    {
        const ProgramLog log{directory.path(), "engine", out, err};
        path = log.path();
        EXPECT_NE(target_of(out), original);
    }
    EXPECT_EQ(target_of(out), original);
    out << "after";
    EXPECT_EQ(contents(path), "");
}

// guards against: an empty log exactly when it is needed, because writing to a missing console
// puts the stream in a failed state and nothing after reaches the file
// expected: with a console that refuses every write, all lines are still in the file
// how: give the streams a buffer that always fails
TEST(ProgramLogTest, KeepsWritingTheFileWhenTheConsoleFails)
{
    const sentiment::test::TempDirectory directory;
    BrokenConsole broken;
    std::ostream out{&broken};
    std::ostream err{&broken};
    std::filesystem::path path;
    {
        const ProgramLog log{directory.path(), "engine", out, err};
        path = log.path();
        out << "first" << std::endl;
        out << 'x' << std::endl;
        err << "second" << std::endl;
        EXPECT_TRUE(out.good());
    }
    EXPECT_NE(contents(path).find("first\n"), std::string::npos);
    EXPECT_NE(contents(path).find("x\n"), std::string::npos);
    EXPECT_NE(contents(path).find("second\n"), std::string::npos);
}

// guards against: logs piling up for ever, or the clean-up deleting files that aren't its own
// expected: only the newest files of this program remain; another program's logs (the dev build's
// included) and anything else in the folder are untouched
// how: fill the folder with old and unrelated files, then start a log that keeps three
TEST(ProgramLogTest, RemovesOnlyItsOwnOldestFiles)
{
    const sentiment::test::TempDirectory directory;
    const std::vector<std::string> unrelated{"engine-dev-20200101-000000-1.log", "engine-notes.log",
                                             "overlay-20200101-000000-1.log"};
    for (const std::string& name : unrelated) {
        std::ofstream{directory.path() / name} << "keep";
    }
    for (int day = 1; day <= 4; ++day) {
        std::ofstream{directory.path() / ("engine-2020010" + std::to_string(day) + "-000000-1.log")} << "old";
    }

    std::ostringstream out;
    std::ostringstream err;
    const ProgramLog log{directory.path(), "engine", out, err, 3};

    std::vector<std::string> expected = unrelated;
    expected.push_back("engine-20200103-000000-1.log");
    expected.push_back("engine-20200104-000000-1.log");
    expected.push_back(log.path().filename().string());
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(files_in(directory.path()), expected);
}

// a path's narrow form can't hold every name, and converting one throws on Windows
TEST(ProgramLogTest, IsNotStoppedByFileNamesOutsideTheCodePage)
{
    const sentiment::test::TempDirectory directory;
    const auto folder = directory.path() / L"\u65e5\u672c";
    std::filesystem::create_directories(folder);
    std::ofstream{folder / L"\u8a18\u9332.log"} << "x";
    std::ostringstream out;
    std::ostringstream err;
    const ProgramLog log{folder, "engine", out, err};
    EXPECT_FALSE(log.path().empty());
}

// a program must start even where it can't write logs
TEST(ProgramLogTest, LeavesTheStreamsAloneWhenThereIsNoFolderForTheFile)
{
    const sentiment::test::TempDirectory directory;
    const auto blocked = directory.path() / "a-file";
    std::ofstream{blocked} << "x";
    std::ostringstream out;
    std::ostringstream err;
    std::streambuf* const original = target_of(out);

    const ProgramLog log{blocked, "engine", out, err};
    EXPECT_TRUE(log.path().empty());
    EXPECT_EQ(target_of(out), original);

    const ProgramLog none{std::filesystem::path{}, "engine", out, err};
    EXPECT_TRUE(none.path().empty());
}

// the engine's threads all report at once; no character may be lost or the program crash. this is a
// smoke test: removing the lock did not make it fail, as the C runtime locks each character itself
TEST(ProgramLogTest, TakesWritesFromSeveralThreads)
{
    const sentiment::test::TempDirectory directory;
    BrokenConsole broken;
    std::ostream out{&broken};
    std::ostream err{&broken};
    std::filesystem::path path;
    {
        const ProgramLog log{directory.path(), "engine", out, err};
        path = log.path();
        std::jthread first{[&out] {
            for (int i = 0; i < 20000; ++i) {
                out << "aaaaaaaa";
            }
        }};
        std::jthread second{[&err] {
            for (int i = 0; i < 20000; ++i) {
                err << "bbbbbbbb";
            }
        }};
    }
    const std::string text = contents(path);
    EXPECT_EQ(std::count(text.begin(), text.end(), 'a'), 160000);
    EXPECT_EQ(std::count(text.begin(), text.end(), 'b'), 160000);
}

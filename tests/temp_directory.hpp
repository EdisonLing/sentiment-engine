// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <windows.h>

#include <filesystem>
#include <string>
#include <system_error>

namespace sentiment::test {

// empty folder unique to the current test and process, deleted with everything in it on destruction
class TempDirectory {
public:
    // creates %TEMP%\sentiment-test-<test>-<pid>, clearing leftovers from an earlier crashed run
    TempDirectory()
    {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        path_ = std::filesystem::temp_directory_path() /
                (std::string{"sentiment-test-"} + test->name() + "-" +
                 std::to_string(::GetCurrentProcessId()));
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }

    // removes the folder; errors are ignored so cleanup never fails a test
    ~TempDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    // the folder's path
    const std::filesystem::path& path() const
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

} // namespace sentiment::test

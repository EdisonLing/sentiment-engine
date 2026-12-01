// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <windows.h>

#include <filesystem>

namespace sentiment::test {

// holds a file open the way a careless reader would: without delete sharing, which blocks
// replacing or deleting it until the reader closes
class BlockingReader {
public:
    // opens an existing file for reading; check is_open() afterwards
    explicit BlockingReader(const std::filesystem::path& path)
        : handle_{::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)}
    {
    }

    // closes the file if still open
    ~BlockingReader()
    {
        close();
    }

    BlockingReader(const BlockingReader&) = delete;
    BlockingReader& operator=(const BlockingReader&) = delete;

    // true while the file is held open
    bool is_open() const
    {
        return handle_ != INVALID_HANDLE_VALUE;
    }

    // releases the file early; safe to call more than once
    void close()
    {
        if (is_open()) {
            ::CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE handle_;
};

} // namespace sentiment::test

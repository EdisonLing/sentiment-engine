// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <ostream>
#include <streambuf>
#include <string>

namespace sentiment::platform {

// how many log files of one program are kept, the current one included
inline constexpr std::size_t kKeptLogFiles = 10;

// %LOCALAPPDATA%\Sentiment\logs, or an empty path if Windows can't say where that is
std::filesystem::path default_log_directory() noexcept;

// copies everything written to two streams (a program's cout and cerr) into a log file for as
// long as it lives, so messages are kept when there is no console to read them. each run gets its
// own file, <program>-<date>-<time>-<pid>.log, each line starting with the time; the oldest files
// of the same program are removed. it never gets in the program's way: if the file can't be made
// the streams are left alone, and a console that can't be written to doesn't stop the file
class ProgramLog {
public:
    // starts copying out and err into a new file in directory (created if missing), keeping at
    // most keep files of this program. never throws for a folder or file problem
    ProgramLog(const std::filesystem::path& directory, const std::string& program, std::ostream& out,
               std::ostream& err, std::size_t keep = kKeptLogFiles);

    // gives the streams back what they wrote to before
    ~ProgramLog();

    ProgramLog(const ProgramLog&) = delete;
    ProgramLog& operator=(const ProgramLog&) = delete;

    // the file being written, or an empty path if there is none
    const std::filesystem::path& path() const { return path_; }

private:
    // the file both streams share
    struct LogFile {
        // appends text, putting the time before each new line and flushing at each end of line
        void write(const char* text, std::size_t length);

        std::mutex mutex;
        std::ofstream stream;
        bool at_line_start = true;
    };

    // a stream buffer that passes text on to the console's buffer and to the file
    class Tee : public std::streambuf {
    public:
        // writes to console (which may be null) and file
        Tee(std::streambuf* console, LogFile& file);

    protected:
        // one character
        int_type overflow(int_type character) override;

        // a run of characters
        std::streamsize xsputn(const char* text, std::streamsize length) override;

        // flushes the console; the file flushes itself
        int sync() override;

    private:
        std::streambuf* console_;
        LogFile& file_;
    };

    std::filesystem::path path_;
    LogFile file_;
    std::ostream& out_;
    std::ostream& err_;
    std::streambuf* out_console_ = nullptr;
    std::streambuf* err_console_ = nullptr;
    std::unique_ptr<Tee> out_tee_;
    std::unique_ptr<Tee> err_tee_;
};

} // namespace sentiment::platform

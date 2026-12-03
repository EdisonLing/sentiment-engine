// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/program_log.hpp"

#include "platform/filesystem.hpp"
#include "platform/process.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <exception>
#include <iomanip>
#include <regex>
#include <sstream>
#include <system_error>
#include <vector>

namespace sentiment::platform {

namespace {

// the local time written with a std::put_time format
std::string now_as(const char* format)
{
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
    localtime_s(&local, &now);
    std::ostringstream text;
    text << std::put_time(&local, format);
    return text.str();
}

// removes the oldest of this program's log files until at most keep remain. only names this class
// makes are touched, and one that can't be removed (still open) is left
void remove_old_logs(const std::filesystem::path& directory, const std::string& program, std::size_t keep)
{
    const std::wregex name{std::wstring{program.begin(), program.end()} + LR"(-\d{8}-\d{6}-\d+\.log)"};
    std::vector<std::filesystem::path> logs;
    for (const auto& entry : std::filesystem::directory_iterator{directory}) {
        if (entry.is_regular_file() && std::regex_match(entry.path().filename().native(), name)) {
            logs.push_back(entry.path());
        }
    }
    // the date and time in the name put them oldest first
    std::sort(logs.begin(), logs.end());
    for (std::size_t i = 0; i + keep < logs.size(); ++i) {
        std::error_code ignored;
        std::filesystem::remove(logs[i], ignored);
    }
}

} // namespace

// logging is optional, so a failure to find the folder is not the program's problem
std::filesystem::path default_log_directory() noexcept
{
    try {
        return local_app_data_dir() / "Sentiment" / "logs";
    } catch (const std::exception&) {
        return {};
    }
}

// the time goes in front of the first character of a line, not after the last
void ProgramLog::LogFile::write(const char* text, std::size_t length)
{
    const std::lock_guard lock{mutex};
    for (std::size_t i = 0; i < length; ++i) {
        if (at_line_start) {
            stream << now_as("%Y-%m-%d %H:%M:%S ");
            at_line_start = false;
        }
        stream.put(text[i]);
        if (text[i] == '\n') {
            at_line_start = true;
            // so the line is there even if the program is killed
            stream.flush();
        }
    }
}

// keeps where to pass text on to
ProgramLog::Tee::Tee(std::streambuf* console, LogFile& file)
    : console_{console}
    , file_{file}
{
}

// there is no buffer here, so every single character arrives this way
ProgramLog::Tee::int_type ProgramLog::Tee::overflow(int_type character)
{
    if (!traits_type::eq_int_type(character, traits_type::eof())) {
        const char text = traits_type::to_char_type(character);
        xsputn(&text, 1);
    }
    return traits_type::not_eof(character);
}

// reports success even if the console fails: a failure would put the stream in a bad state and
// stop the file too
std::streamsize ProgramLog::Tee::xsputn(const char* text, std::streamsize length)
{
    if (console_ != nullptr) {
        console_->sputn(text, length);
    }
    file_.write(text, static_cast<std::size_t>(length));
    return length;
}

// a console that can't be flushed is ignored for the same reason
int ProgramLog::Tee::sync()
{
    if (console_ != nullptr) {
        console_->pubsync();
    }
    return 0;
}

// old files go first, so the new one is always among the ones kept
ProgramLog::ProgramLog(const std::filesystem::path& directory, const std::string& program, std::ostream& out,
                       std::ostream& err, std::size_t keep)
    : out_{out}
    , err_{err}
{
    if (directory.empty()) {
        return;
    }
    try {
        std::filesystem::create_directories(directory);
        remove_old_logs(directory, program, keep > 0 ? keep - 1 : 0);
        const std::filesystem::path path = directory / (program + "-" + now_as("%Y%m%d-%H%M%S") + "-" +
                                                        std::to_string(current_process_id()) + ".log");
        file_.stream.open(path, std::ios::app);
        if (!file_.stream) {
            return;
        }
        path_ = path;
    } catch (const std::exception&) {
        return;
    }
    out_console_ = out_.rdbuf();
    err_console_ = err_.rdbuf();
    out_tee_ = std::make_unique<Tee>(out_console_, file_);
    err_tee_ = std::make_unique<Tee>(err_console_, file_);
    out_.rdbuf(out_tee_.get());
    err_.rdbuf(err_tee_.get());
}

// only if the streams were taken over
ProgramLog::~ProgramLog()
{
    if (out_tee_) {
        out_.rdbuf(out_console_);
        err_.rdbuf(err_console_);
    }
}

} // namespace sentiment::platform

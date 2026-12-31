// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::platform {

// a process that runs
struct ProcessInfo {
    std::uint32_t id = 0;
    // the process that started it, which may have ended; its id may be another process's by now
    std::uint32_t parent_id = 0;
    // the file name of its program (UTF-8), such as Discord.exe
    std::string program;

    bool operator==(const ProcessInfo&) const = default;
};

// every process, in the order Windows lists them. none of them is opened, so nothing is asked of
// programs that guard against that. empty if Windows can't say
std::vector<ProcessInfo> list_processes();

// whether the first process was there before the second, by when Windows started them, so it can have
// started it: ids are used again, and a process keeps that of its starter. true if Windows won't say
bool started_before(std::uint32_t first, std::uint32_t second);

// whether two file names (UTF-8) are the same to Windows, which ignores case
bool same_program_name(std::string_view a, std::string_view b);

} // namespace sentiment::platform

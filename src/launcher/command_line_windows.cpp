// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/command_line.hpp"

#include <windows.h>

#include <shellapi.h>

#include <string_view>

namespace sentiment::launcher {

// split the way programs are given their arguments; a command line that can't be split asks nothing
bool is_quit_request(const wchar_t* command_line)
{
    int count = 0;
    wchar_t** arguments = ::CommandLineToArgvW(command_line, &count);
    if (arguments == nullptr) {
        return false;
    }
    const bool quit = count == 2 && std::wstring_view{arguments[1]} == L"--quit";
    ::LocalFree(static_cast<void*>(arguments));
    return quit;
}

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/processes.hpp"

#include <windows.h>

#include <tlhelp32.h>

#include <cstddef>

namespace sentiment::platform {

namespace {

// a name of Windows's as UTF-8. what isn't valid in it is replaced, so an odd name can't throw
std::string to_utf8(const wchar_t* text)
{
    // counts the zero at the end too
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    result.resize(result.empty() ? 0 : result.size() - 1);
    return result;
}

// UTF-8 as Windows's functions take it
std::wstring to_wide(std::string_view text)
{
    const int size =
        ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

} // namespace

// Windows makes a list of its own for this, which is closed again
std::vector<ProcessInfo> list_processes()
{
    std::vector<ProcessInfo> processes;
    const HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return processes;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = ::Process32FirstW(snapshot, &entry); more; more = ::Process32NextW(snapshot, &entry)) {
        processes.push_back({entry.th32ProcessID, entry.th32ParentProcessID, to_utf8(entry.szExeFile)});
    }
    ::CloseHandle(snapshot);
    return processes;
}

// by the rules the file system compares names with
bool same_program_name(std::string_view a, std::string_view b)
{
    const std::wstring wide_a = to_wide(a);
    const std::wstring wide_b = to_wide(b);
    return ::CompareStringOrdinal(wide_a.c_str(), static_cast<int>(wide_a.size()), wide_b.c_str(),
                                  static_cast<int>(wide_b.size()), TRUE) == CSTR_EQUAL;
}

} // namespace sentiment::platform

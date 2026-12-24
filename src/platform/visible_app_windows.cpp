// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/visible_app.hpp"

#include "platform/monitors.hpp"
#include "platform/process.hpp"

#include <windows.h>

#include <dwmapi.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <optional>
#include <vector>

namespace sentiment::platform {

namespace {

// the UTF-8 of Windows's text
std::string narrow(const std::wstring& text)
{
    if (text.empty()) {
        return {};
    }
    const int size = static_cast<int>(text.size());
    const int length = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), length, nullptr, nullptr);
    return result;
}

// one text of a version resource in its first language, or empty if it has none
std::wstring version_text(const std::vector<std::byte>& resource, const wchar_t* name)
{
    struct Language {
        WORD language;
        WORD code_page;
    };
    Language* language = nullptr;
    UINT size = 0;
    if (!::VerQueryValueW(resource.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&language), &size) ||
        size < sizeof(Language)) {
        return {};
    }
    wchar_t key[80];
    std::swprintf(key, std::size(key), L"\\StringFileInfo\\%04x%04x\\%ls", language->language, language->code_page, name);
    wchar_t* text = nullptr;
    if (!::VerQueryValueW(resource.data(), key, reinterpret_cast<void**>(&text), &size) || size == 0) {
        return {};
    }
    // the length may count the end of the text, and some programs pad it with spaces
    std::wstring result{text, ::wcsnlen(text, size)};
    while (!result.empty() && std::iswspace(result.back())) {
        result.pop_back();
    }
    return result;
}

// the program that owns the window, or an empty path if Windows won't say
std::filesystem::path program_of(HWND window)
{
    DWORD pid = 0;
    ::GetWindowThreadProcessId(window, &pid);
    const std::optional<ProcessHandle> process = ProcessHandle::open(pid);
    return process ? process->program_path() : std::filesystem::path{};
}

// whether the file's name is this one, in any case
bool is_named(const std::filesystem::path& program, const wchar_t* name)
{
    return ::_wcsicmp(program.filename().c_str(), name) == 0;
}

// the program shown in the window. Windows hosts Store apps in a frame of its own, with the app's
// window inside
std::filesystem::path shown_program(HWND window)
{
    std::filesystem::path program = program_of(window);
    if (!is_named(program, L"ApplicationFrameHost.exe")) {
        return program;
    }
    std::filesystem::path hosted;
    ::EnumChildWindows(
        window,
        [](HWND child, LPARAM result) -> BOOL {
            std::filesystem::path owner = program_of(child);
            if (owner.empty() || is_named(owner, L"ApplicationFrameHost.exe")) {
                return TRUE;
            }
            *reinterpret_cast<std::filesystem::path*>(result) = std::move(owner);
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&hosted));
    return hosted;
}

// whether a person would call this an open window: not hidden, minimized, on another virtual
// desktop, a helper such as an overlay, or part of the desktop itself
bool is_app_window(HWND window)
{
    if (!::IsWindowVisible(window) || ::IsIconic(window)) {
        return false;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(::DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    if ((::GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT)) != 0) {
        return false;
    }
    RECT area{};
    if (!::GetWindowRect(window, &area) || ::IsRectEmpty(&area)) {
        return false;
    }
    wchar_t type[32] = L"";
    ::GetClassNameW(window, type, static_cast<int>(std::size(type)));
    const std::wstring name{type};
    return name != L"Progman" && name != L"WorkerW" && name != L"Shell_TrayWnd" && name != L"Shell_SecondaryTrayWnd";
}

// one of our own programs, which a clip is never named after
bool is_sentiment(const std::filesystem::path& program)
{
    std::wstring name = program.stem().wstring();
    std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return std::towlower(c); });
    return name.find(L"sentiment") != std::wstring::npos;
}

// what Windows shows over everything while the PC is locked
bool is_lock_screen(const std::filesystem::path& program)
{
    return is_named(program, L"LockApp.exe") || is_named(program, L"LogonUI.exe");
}

// a search through the windows, from the top one down
struct Search {
    // nullptr when any monitor counts
    HMONITOR monitor = nullptr;
    std::filesystem::path found;
};

// ends the search at the first window of an app on the monitor, or at the lock screen
BOOL CALLBACK look_at(HWND window, LPARAM data)
{
    auto& search = *reinterpret_cast<Search*>(data);
    if (search.monitor != nullptr && ::MonitorFromWindow(window, MONITOR_DEFAULTTONULL) != search.monitor) {
        return TRUE;
    }
    if (!is_app_window(window)) {
        return TRUE;
    }
    std::filesystem::path program = shown_program(window);
    if (program.empty() || is_sentiment(program)) {
        return TRUE;
    }
    // it hides every app, so the search ends there with none
    if (is_lock_screen(program)) {
        return FALSE;
    }
    search.found = std::move(program);
    return FALSE;
}

} // namespace

// the window in use comes first: a small window kept on top of a game isn't what is being recorded
std::string visible_app_name(const std::string& monitor_id)
{
    Search search;
    for (const MonitorInfo& monitor : list_monitors()) {
        if (monitor.id == monitor_id) {
            const RECT area{monitor.bounds.left, monitor.bounds.top, monitor.bounds.left + monitor.bounds.width,
                            monitor.bounds.top + monitor.bounds.height};
            search.monitor = ::MonitorFromRect(&area, MONITOR_DEFAULTTONULL);
        }
    }
    const HWND in_use = ::GetForegroundWindow();
    if (in_use == nullptr || look_at(in_use, reinterpret_cast<LPARAM>(&search)) != FALSE) {
        ::EnumWindows(&look_at, reinterpret_cast<LPARAM>(&search));
    }
    return search.found.empty() ? std::string{} : program_display_name(search.found);
}

// a file without a version resource, or one with empty texts, is named after itself
std::string program_display_name(const std::filesystem::path& program)
{
    DWORD ignored = 0;
    const DWORD size = ::GetFileVersionInfoSizeW(program.c_str(), &ignored);
    std::vector<std::byte> resource(size);
    if (size != 0 && ::GetFileVersionInfoW(program.c_str(), 0, size, resource.data())) {
        for (const wchar_t* name : {L"FileDescription", L"ProductName"}) {
            if (const std::wstring text = version_text(resource, name); !text.empty()) {
                // some programs only repeat their file name there
                const std::filesystem::path file{text};
                return narrow(is_named(program, text.c_str()) ? file.stem().wstring() : text);
            }
        }
    }
    return narrow(program.stem().wstring());
}

} // namespace sentiment::platform

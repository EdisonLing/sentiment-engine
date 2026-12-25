// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/program_window.hpp"

#include "platform/monitors.hpp"
#include "platform/process.hpp"

#include <windows.h>

#include <dwmapi.h>
#include <shellapi.h>

#include <cstddef>
#include <cstdint>
#include <iterator>

namespace sentiment::platform {

namespace {

// the handle Windows's functions take
HWND to_hwnd(WindowHandle window)
{
    return reinterpret_cast<HWND>(static_cast<std::uintptr_t>(window));
}

// the UTF-8 of Windows's text
std::string narrow(const wchar_t* text, int length)
{
    if (length <= 0) {
        return {};
    }
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text, length, result.data(), size, nullptr, nullptr);
    return result;
}

// the process that owns the window, 0 if there is no such window
DWORD owner_of(HWND window)
{
    DWORD process = 0;
    ::GetWindowThreadProcessId(window, &process);
    return process;
}

// there and not hidden by its program
bool is_shown(HWND window)
{
    return ::IsWindow(window) && ::IsWindowVisible(window);
}

// minimized, or cloaked, as windows on another virtual desktop are
bool is_out_of_sight(HWND window)
{
    DWORD cloaked = 0;
    return ::IsIconic(window) ||
           (SUCCEEDED(::DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0);
}

// a search for the largest window of a process
struct Search {
    DWORD process = 0;
    HWND found = nullptr;
    // of the one found; a minimized one counts as the smallest there is
    std::int64_t area = -1;
};

// keeps the window if it is the largest so far
BOOL CALLBACK look_at(HWND window, LPARAM data)
{
    auto& search = *reinterpret_cast<Search*>(data);
    if (owner_of(window) != search.process || !is_shown(window) ||
        (::GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
        return TRUE;
    }
    RECT inside{};
    ::GetClientRect(window, &inside);
    const std::int64_t area =
        is_out_of_sight(window) ? 0 : static_cast<std::int64_t>(inside.right) * static_cast<std::int64_t>(inside.bottom);
    if (area > search.area) {
        search.found = window;
        search.area = area;
    }
    return TRUE;
}

} // namespace

// asked fresh each time, which takes microseconds
std::optional<WindowState> window_state(WindowHandle window)
{
    const HWND handle = to_hwnd(window);
    if (!is_shown(handle)) {
        return std::nullopt;
    }
    const HWND front = ::GetForegroundWindow();
    return WindowState{.minimized = is_out_of_sight(handle),
                       .in_use = front != nullptr && (front == handle || owner_of(front) == owner_of(handle))};
}

// the title is the one Windows keeps, so a window that hangs doesn't hold this up
WindowNames window_names(WindowHandle window)
{
    const HWND handle = to_hwnd(window);
    WindowNames names;
    wchar_t text[512];
    names.title = narrow(text, ::GetWindowTextW(handle, text, static_cast<int>(std::size(text))));
    names.class_name = narrow(text, ::GetClassNameW(handle, text, static_cast<int>(std::size(text))));
    if (const auto process = ProcessHandle::open_to_wait(window_owner(window))) {
        const std::wstring file = process->program_path().filename().wstring();
        names.program = narrow(file.c_str(), static_cast<int>(file.size()));
    }
    return names;
}

// a handle Windows doesn't know has no owner
std::uint32_t window_owner(WindowHandle window)
{
    return static_cast<std::uint32_t>(owner_of(to_hwnd(window)));
}

// goes through the windows of every program
WindowHandle main_window_of(std::uint32_t process_id)
{
    Search search{.process = static_cast<DWORD>(process_id)};
    if (process_id != 0) {
        ::EnumWindows(&look_at, reinterpret_cast<LPARAM>(&search));
    }
    return static_cast<WindowHandle>(reinterpret_cast<std::uintptr_t>(search.found));
}

// the monitors are matched by their place, which no two share
std::string monitor_of_window(WindowHandle window)
{
    const HMONITOR monitor = ::MonitorFromWindow(to_hwnd(window), MONITOR_DEFAULTTONULL);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor == nullptr || !::GetMonitorInfoW(monitor, &info)) {
        return {};
    }
    for (const MonitorInfo& candidate : list_monitors()) {
        if (candidate.bounds.left == info.rcMonitor.left && candidate.bounds.top == info.rcMonitor.top) {
            return candidate.id;
        }
    }
    return {};
}

// what Windows itself goes by to hold back notifications
bool screen_is_taken_over()
{
    QUERY_USER_NOTIFICATION_STATE state{};
    return SUCCEEDED(::SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN;
}

} // namespace sentiment::platform

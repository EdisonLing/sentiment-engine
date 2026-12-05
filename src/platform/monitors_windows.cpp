// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/monitors.hpp"

#include <windows.h>

#include <cwchar>

namespace sentiment::platform {

namespace {

// the UTF-8 of Windows's text
std::string narrow(const wchar_t* text)
{
    const int length = ::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) {
        return {};
    }
    std::string result(static_cast<std::size_t>(length), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
    result.pop_back();
    return result;
}

// a Windows rectangle as a position and size
DesktopArea area_of(const RECT& rect)
{
    return DesktopArea{rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top};
}

// the model name of the monitor showing this display device, or empty if Windows won't say
std::string friendly_name(const wchar_t* device)
{
    UINT32 path_count = 0;
    UINT32 mode_count = 0;
    if (::GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) {
        return {};
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
    if (::QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) !=
        ERROR_SUCCESS) {
        return {};
    }
    paths.resize(path_count);
    for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path.sourceInfo.adapterId,
                         path.sourceInfo.id};
        if (::DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS ||
            std::wcscmp(device, source.viewGdiDeviceName) != 0) {
            continue;
        }
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId,
                         path.targetInfo.id};
        if (::DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS) {
            return narrow(target.monitorFriendlyDeviceName);
        }
        break;
    }
    return {};
}

// adds one monitor to the list; the id is read the way libobs's monitor capture reads it
BOOL CALLBACK collect(HMONITOR monitor, HDC, LPRECT, LPARAM result)
{
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!::GetMonitorInfoW(monitor, &info)) {
        return TRUE;
    }
    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);
    const bool found = ::EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME) != FALSE;
    reinterpret_cast<std::vector<MonitorInfo>*>(result)->push_back(MonitorInfo{
        .id = narrow(found ? device.DeviceID : info.szDevice),
        .name = friendly_name(info.szDevice),
        .bounds = area_of(info.rcMonitor),
        .work_area = area_of(info.rcWork),
        .primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0,
    });
    return TRUE;
}

} // namespace

// asked fresh each time, as monitors come and go
std::vector<MonitorInfo> list_monitors()
{
    std::vector<MonitorInfo> monitors;
    ::EnumDisplayMonitors(nullptr, nullptr, &collect, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

} // namespace sentiment::platform

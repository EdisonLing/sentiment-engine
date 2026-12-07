// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/overlay_window.hpp"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace sentiment::overlay {

namespace {

constexpr const wchar_t* kWindowClass = L"SentimentOverlayWindow";

// the window handle, typed
HWND handle_of(void* window)
{
    return static_cast<HWND>(window);
}

// registers the window class the first time it is needed
void register_window_class()
{
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = ::DefWindowProcW;
    description.hInstance = ::GetModuleHandleW(nullptr);
    description.lpszClassName = kWindowClass;
    if (::RegisterClassExW(&description) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        throw std::runtime_error{"can't register the overlay window class"};
    }
}

// puts the picture on the screen at the position, with its own transparency per pixel
void paint(HWND window, const BadgeImage& image, const ScreenRect& position)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = image.width;
    // negative: the rows run from the top, as the picture's do
    info.bmiHeader.biHeight = -image.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    const HDC screen = ::GetDC(nullptr);
    const HDC memory = ::CreateCompatibleDC(screen);
    void* bits = nullptr;
    const HBITMAP bitmap = ::CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap != nullptr) {
        std::copy(image.pixels.begin(), image.pixels.end(), static_cast<std::uint32_t*>(bits));
        const HGDIOBJ previous = ::SelectObject(memory, bitmap);
        POINT at{position.left, position.top};
        SIZE size{position.width, position.height};
        POINT from{0, 0};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        ::UpdateLayeredWindow(window, screen, &at, &size, memory, &from, 0, &blend, ULW_ALPHA);
        ::SelectObject(memory, previous);
        ::DeleteObject(bitmap);
    }
    ::DeleteDC(memory);
    ::ReleaseDC(nullptr, screen);
}

} // namespace

namespace {

// a named monitor is never swapped for another; a captured one that is gone is
const platform::MonitorInfo& overlay_monitor_info(const std::vector<platform::MonitorInfo>& monitors, const OverlayOptions& options,
                        const std::string& captured_id)
{
    const platform::MonitorInfo* chosen = nullptr;
    if (!options.primary_monitor) {
        if (options.monitor >= monitors.size()) {
            throw std::runtime_error{"there is no monitor " + std::to_string(options.monitor) + " (Windows lists " +
                                     std::to_string(monitors.size()) + ")"};
        }
        chosen = &monitors[options.monitor];
    } else {
        for (const platform::MonitorInfo& monitor : monitors) {
            if (!captured_id.empty() && monitor.id == captured_id) {
                chosen = &monitor;
                break;
            }
            if (monitor.primary) {
                chosen = &monitor;
            }
        }
    }
    if (chosen == nullptr) {
        throw std::runtime_error{"there is no monitor to show on"};
    }
    return *chosen;
}

} // namespace

// without the taskbar
ScreenRect overlay_area(const std::vector<platform::MonitorInfo>& monitors, const OverlayOptions& options,
                        const std::string& captured_id)
{
    const platform::DesktopArea& work = overlay_monitor_info(monitors, options, captured_id).work_area;
    return ScreenRect{work.left, work.top, work.width, work.height};
}

// all of it
ScreenRect overlay_monitor(const std::vector<platform::MonitorInfo>& monitors, const OverlayOptions& options,
                           const std::string& captured_id)
{
    const platform::DesktopArea& bounds = overlay_monitor_info(monitors, options, captured_id).bounds;
    return ScreenRect{bounds.left, bounds.top, bounds.width, bounds.height};
}

// transparent to input, on top, never active, not in the task bar, layered for per-pixel alpha
OverlayWindow::OverlayWindow(const OverlayOptions& options)
    : options_{options}
    , area_{overlay_area(platform::list_monitors(), options, {})}
    , scale_{badge_scale(area_.height)}
{
    register_window_class();
    const HWND window = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kWindowClass,
        L"Sentiment overlay", WS_POPUP, area_.left, area_.top, 1, 1, nullptr, nullptr,
        ::GetModuleHandleW(nullptr), nullptr);
    if (window == nullptr) {
        throw std::runtime_error{"can't create the overlay window (error " + std::to_string(::GetLastError()) + ")"};
    }
    // without this the indicator would be part of every clip, which only --capturable wants
    if (!options.capturable && !::SetWindowDisplayAffinity(window, WDA_EXCLUDEFROMCAPTURE)) {
        const DWORD error = ::GetLastError();
        ::DestroyWindow(window);
        throw std::runtime_error{"can't keep the overlay out of captures (error " + std::to_string(error) + ")"};
    }
    window_ = window;
}

// the window goes with the object
OverlayWindow::~OverlayWindow()
{
    ::DestroyWindow(handle_of(window_));
}

// a desktop that is being rearranged may briefly have no usable monitor, so the last place stays
void OverlayWindow::follow(const std::string& captured_id)
{
    const auto now = std::chrono::steady_clock::now();
    if (captured_id == followed_ && now - looked_ < std::chrono::seconds{1}) {
        return;
    }
    followed_ = captured_id;
    looked_ = now;
    ScreenRect area;
    try {
        area = overlay_area(platform::list_monitors(), options_, captured_id);
    } catch (const std::runtime_error&) {
        return;
    }
    if (area == area_) {
        return;
    }
    area_ = area;
    scale_ = badge_scale(area_.height);
    // drawn again even though the badge is the same
    shown_.reset();
}

// redraws only when the badge changed; shows without activating, and again raises it above other
// topmost windows
void OverlayWindow::show(const Badge& badge)
{
    if (shown_ && *shown_ == badge) {
        return;
    }
    shown_ = badge;
    const BadgeImage image = render_badge(badge, options_.corner, scale_);
    const HWND window = handle_of(window_);
    if (image.empty()) {
        ::ShowWindow(window, SW_HIDE);
        return;
    }
    paint(window, image, badge_position(area_, options_.corner, image.width, image.height, scale_));
    ::SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

} // namespace sentiment::overlay

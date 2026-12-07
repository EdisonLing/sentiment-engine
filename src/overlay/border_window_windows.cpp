// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/border_window.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace sentiment::overlay {

namespace {

constexpr const wchar_t* kWindowClass = L"SentimentOverlayBorder";
constexpr UINT_PTR kFrameTimer = 1;
// about one frame at 60 Hz
constexpr UINT kFrameMilliseconds = 15;
// the widths on a 1080p monitor
constexpr double kLineWidth = 3;
constexpr double kShadeWidth = 1;
constexpr std::array<Edge, 4> kEdges{Edge::top, Edge::right, Edge::left, Edge::bottom};

// the window handle, typed
HWND handle_of(void* window)
{
    return static_cast<HWND>(window);
}

} // namespace

// hands paint and timer messages to the object stored in the window
struct BorderWindow::Messages {
    static LRESULT CALLBACK handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* self = reinterpret_cast<BorderWindow*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self != nullptr && message == WM_PAINT) {
            self->paint(window);
            return 0;
        }
        if (self != nullptr && message == WM_TIMER && wparam == kFrameTimer) {
            self->step();
            return 0;
        }
        return ::DefWindowProcW(window, message, wparam, lparam);
    }
};

// the windows go with the object, and their timer with them
BorderWindow::~BorderWindow()
{
    for (void* window : windows_) {
        if (window != nullptr) {
            ::DestroyWindow(handle_of(window));
        }
    }
}

// the first window carries the timer
void BorderWindow::play(const ScreenRect& monitor, double scale, const BorderPlan& plan)
{
    if (!create_windows()) {
        return;
    }
    finish();
    monitor_ = monitor;
    mirrored_ = plan.mirrored;
    line_ = static_cast<int>(std::lround(kLineWidth * scale));
    shade_ = std::max(1, static_cast<int>(std::lround(kShadeWidth * scale)));
    if (::SetTimer(handle_of(windows_.front()), kFrameTimer, kFrameMilliseconds, nullptr) == 0) {
        return;
    }
    playing_ = true;
    placed_.fill({});
    animation_.start(Clock::now(), plan);
    step();
}

// layered and transparent so clicks pass through, and kept out of every capture
bool BorderWindow::create_windows()
{
    if (windows_.back() != nullptr) {
        return true;
    }
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    // a resized window is painted whole, as its line moves with its far side
    description.style = CS_HREDRAW | CS_VREDRAW;
    description.lpfnWndProc = &Messages::handle;
    description.hInstance = ::GetModuleHandleW(nullptr);
    description.lpszClassName = kWindowClass;
    if (::RegisterClassExW(&description) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    for (void*& slot : windows_) {
        if (slot != nullptr) {
            continue;
        }
        const HWND window = ::CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kWindowClass,
            L"Sentiment border", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        if (window == nullptr) {
            return false;
        }
        if (!::SetLayeredWindowAttributes(window, 0, 255, LWA_ALPHA) ||
            (!capturable_ && !::SetWindowDisplayAffinity(window, WDA_EXCLUDEFROMCAPTURE))) {
            ::DestroyWindow(window);
            return false;
        }
        ::SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        slot = window;
    }
    return true;
}

// the timer decides only how often to look: the place comes from the time, so a late frame skips
// ahead instead of slowing the animation down
void BorderWindow::step()
{
    const std::optional<Span> span = animation_.lit(Clock::now());
    if (!span) {
        finish();
        return;
    }
    for (const Edge edge : kEdges) {
        const HWND window = handle_of(windows_[static_cast<std::size_t>(edge)]);
        ScreenRect rect = edge_rect(edge, *span, monitor_, line_ + shade_);
        if (mirrored_) {
            rect = mirrored_in(rect, monitor_);
        }
        ScreenRect& placed = placed_[static_cast<std::size_t>(edge)];
        if (rect == placed) {
            continue;
        }
        placed = rect;
        if (rect.width <= 0 || rect.height <= 0) {
            ::ShowWindow(window, SW_HIDE);
            continue;
        }
        ::SetWindowPos(window, HWND_TOPMOST, rect.left, rect.top, rect.width, rect.height,
                       SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ::UpdateWindow(window);
    }
}

// nothing is left running
void BorderWindow::finish()
{
    playing_ = false;
    if (windows_.front() != nullptr) {
        ::KillTimer(handle_of(windows_.front()), kFrameTimer);
    }
    for (void* window : windows_) {
        if (window != nullptr) {
            ::ShowWindow(handle_of(window), SW_HIDE);
        }
    }
}

// dark all over, then white over the side that lies on the monitor's edge
void BorderWindow::paint(void* window) const
{
    PAINTSTRUCT paint_info{};
    const HDC context = ::BeginPaint(handle_of(window), &paint_info);
    RECT area{};
    ::GetClientRect(handle_of(window), &area);
    const HBRUSH dark = ::CreateSolidBrush(RGB(40, 40, 44));
    ::FillRect(context, &area, dark);
    ::DeleteObject(dark);
    // a mirrored right edge lies on the left
    const bool left_side = (window == windows_[static_cast<std::size_t>(Edge::left)]) != mirrored_;
    if (window == windows_[static_cast<std::size_t>(Edge::top)]) {
        area.bottom = line_;
    } else if (window == windows_[static_cast<std::size_t>(Edge::bottom)]) {
        area.top = area.bottom - line_;
    } else if (left_side) {
        area.right = line_;
    } else {
        area.left = area.right - line_;
    }
    ::FillRect(context, &area, static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH)));
    ::EndPaint(handle_of(window), &paint_info);
}

} // namespace sentiment::overlay

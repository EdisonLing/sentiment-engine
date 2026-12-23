// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/tray_icon.hpp"

#include <windows.h>

#include <shellapi.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <utility>

namespace sentiment::launcher {

namespace {

constexpr const wchar_t* kWindowClass = L"SentimentLauncherWindow";
// what the icon sends the window
constexpr UINT kIconMessage = WM_APP + 1;
constexpr UINT kIconId = 1;
constexpr UINT kTickMilliseconds = 100;

// the window handle, typed
HWND handle_of(void* window)
{
    return static_cast<HWND>(window);
}

// Explorer sends this to every window when it (re)creates the task bar
UINT taskbar_created_message()
{
    static const UINT message = ::RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

// the pixel (0xAARRGGBB) each colour of the dot is drawn with
std::uint32_t pixel_of(IconColour colour)
{
    switch (colour) {
    case IconColour::red:
        return 0xFFE83838;
    case IconColour::dim_red:
        return 0xFF6E2020;
    case IconColour::grey:
        return 0xFFC8C8CC;
    case IconColour::dark_grey:
        break;
    }
    return 0xFF585858;
}

// a dot, like the overlay's, drawn here so there is no icon file to ship
HICON make_icon(IconColour colour)
{
    const int size = ::GetSystemMetrics(SM_CXSMICON);
    BITMAPV5HEADER header{};
    header.bV5Size = sizeof(header);
    header.bV5Width = size;
    header.bV5Height = -size;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00FF0000;
    header.bV5GreenMask = 0x0000FF00;
    header.bV5BlueMask = 0x000000FF;
    header.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    const HBITMAP color = ::CreateDIBSection(nullptr, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits,
                                             nullptr, 0);
    const HBITMAP mask = ::CreateBitmap(size, size, 1, 1, nullptr);
    HICON icon = nullptr;
    if (color != nullptr && mask != nullptr) {
        auto* pixels = static_cast<std::uint32_t*>(bits);
        const double middle = (size - 1) / 2.0;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const double distance = (x - middle) * (x - middle) + (y - middle) * (y - middle);
                pixels[y * size + x] = distance <= middle * middle ? pixel_of(colour) : 0;
            }
        }
        ICONINFO info{};
        info.fIcon = TRUE;
        info.hbmColor = color;
        info.hbmMask = mask;
        icon = ::CreateIconIndirect(&info);
    }
    if (color != nullptr) {
        ::DeleteObject(color);
    }
    if (mask != nullptr) {
        ::DeleteObject(mask);
    }
    return icon;
}

// builds a menu of the items; each line that can be chosen is added to chosen, and its number is
// its place there, counted from 1. Windows destroys the submenus with the menu
HMENU build_menu(const std::vector<MenuItem>& items, std::vector<const MenuItem*>& chosen)
{
    const HMENU menu = ::CreatePopupMenu();
    for (const MenuItem& item : items) {
        const UINT mark = item.checked ? MF_CHECKED : MF_UNCHECKED;
        if (item.label.empty()) {
            ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        } else if (!item.children.empty()) {
            const HMENU submenu = build_menu(item.children, chosen);
            ::AppendMenuW(menu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(submenu), item.label.c_str());
        } else {
            chosen.push_back(&item);
            ::AppendMenuW(menu, MF_STRING | mark, chosen.size(), item.label.c_str());
        }
    }
    return menu;
}

// the fields every call about our icon needs
NOTIFYICONDATAW icon_data(void* window)
{
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = handle_of(window);
    data.uID = kIconId;
    return data;
}

// copies text into a fixed field, cut to fit
template <std::size_t Size>
void copy_text(wchar_t (&field)[Size], const std::wstring& text)
{
    const std::size_t length = std::min(text.size(), Size - 1);
    std::copy_n(text.begin(), length, field);
    field[length] = L'\0';
}

} // namespace

// the handlers run inside DispatchMessage, where an exception has nowhere to go
template <typename Call>
void TrayIcon::guarded(Call&& call) noexcept
{
    try {
        call();
    } catch (const std::exception& error) {
        try {
            if (callbacks_.failed) {
                callbacks_.failed(error.what());
            }
        } catch (...) {
            // reporting failed too; carrying on is all that is left
        }
    }
}

struct TrayIcon::Messages {
    // finds the object behind the window and passes on what concerns it
    static LRESULT CALLBACK handle(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* self = reinterpret_cast<TrayIcon*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self == nullptr) {
            return ::DefWindowProcW(window, message, wparam, lparam);
        }
        if (message == taskbar_created_message()) {
            self->add_icon();
            return 0;
        }
        switch (message) {
        case kIconMessage:
            if (LOWORD(lparam) == WM_RBUTTONUP || LOWORD(lparam) == WM_LBUTTONUP) {
                self->guarded([self] { self->show_menu(); });
            }
            return 0;
        case WM_TIMER:
            self->guarded([self] { self->callbacks_.tick(); });
            return 0;
        case WM_CLOSE:
            self->guarded([self] { self->callbacks_.close(false); });
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wparam != FALSE) {
                self->guarded([self] { self->callbacks_.close(true); });
            }
            return 0;
        default:
            return ::DefWindowProcW(window, message, wparam, lparam);
        }
    }
};

// a normal window that is never shown: a message-only one would miss the end of the session
TrayIcon::TrayIcon(std::wstring window_name, Callbacks callbacks)
    : callbacks_{std::move(callbacks)}
{
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = &Messages::handle;
    description.hInstance = ::GetModuleHandleW(nullptr);
    description.lpszClassName = kWindowClass;
    if (::RegisterClassExW(&description) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        throw std::runtime_error{"can't register the launcher window class"};
    }
    const HWND window = ::CreateWindowExW(0, kWindowClass, window_name.c_str(), WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
                                          nullptr, description.hInstance, nullptr);
    if (window == nullptr) {
        throw std::runtime_error{"can't create the launcher window"};
    }
    window_ = window;
    ::SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    icon_ = make_icon(colour_);
    add_icon();
    ::SetTimer(window, 1, kTickMilliseconds, nullptr);
}

// the icon goes before the window it reports to
TrayIcon::~TrayIcon()
{
    NOTIFYICONDATAW data = icon_data(window_);
    ::Shell_NotifyIconW(NIM_DELETE, &data);
    ::SetWindowLongPtrW(handle_of(window_), GWLP_USERDATA, 0);
    ::DestroyWindow(handle_of(window_));
    if (icon_ != nullptr) {
        ::DestroyIcon(static_cast<HICON>(icon_));
    }
}

// fails quietly at login before the task bar exists; the TaskbarCreated message tries again
void TrayIcon::add_icon()
{
    NOTIFYICONDATAW data = icon_data(window_);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = kIconMessage;
    data.hIcon = static_cast<HICON>(icon_);
    copy_text(data.szTip, tooltip_);
    ::Shell_NotifyIconW(NIM_ADD, &data);
}

// only tells Windows when the text changes
void TrayIcon::set_tooltip(const std::wstring& text)
{
    if (text == tooltip_) {
        return;
    }
    tooltip_ = text;
    NOTIFYICONDATAW data = icon_data(window_);
    data.uFlags = NIF_TIP;
    copy_text(data.szTip, tooltip_);
    ::Shell_NotifyIconW(NIM_MODIFY, &data);
}

// only tells Windows when the colour changes; the old icon goes once the new one is shown
void TrayIcon::set_colour(IconColour colour)
{
    if (colour == colour_) {
        return;
    }
    const HICON icon = make_icon(colour);
    if (icon == nullptr) {
        return;
    }
    const auto old = static_cast<HICON>(icon_);
    icon_ = icon;
    colour_ = colour;
    NOTIFYICONDATAW data = icon_data(window_);
    data.uFlags = NIF_ICON;
    data.hIcon = icon;
    ::Shell_NotifyIconW(NIM_MODIFY, &data);
    if (old != nullptr) {
        ::DestroyIcon(old);
    }
}

// Windows decides how and for how long to show it
void TrayIcon::notify(const std::wstring& text)
{
    NOTIFYICONDATAW data = icon_data(window_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_WARNING;
    copy_text(data.szInfoTitle, L"Sentiment");
    copy_text(data.szInfo, text);
    ::Shell_NotifyIconW(NIM_MODIFY, &data);
}

// the window is brought forward first, or the menu stays open when the user clicks elsewhere
void TrayIcon::show_menu()
{
    const std::vector<MenuItem> items = callbacks_.menu();
    std::vector<const MenuItem*> lines;
    const HMENU menu = build_menu(items, lines);
    POINT at{};
    ::GetCursorPos(&at);
    ::SetForegroundWindow(handle_of(window_));
    const int chosen = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, handle_of(window_),
                                        nullptr);
    ::DestroyMenu(menu);
    if (chosen > 0 && lines[chosen - 1]->chosen) {
        lines[chosen - 1]->chosen();
    }
}

// posted, not sent, so this never waits on a launcher that is busy
bool quit_running_launcher(const std::wstring& window_name)
{
    const HWND window = ::FindWindowW(kWindowClass, window_name.c_str());
    return window != nullptr && ::PostMessageW(window, WM_CLOSE, 0, 0) != FALSE;
}

} // namespace sentiment::launcher

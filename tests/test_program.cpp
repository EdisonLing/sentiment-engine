// SPDX-License-Identifier: GPL-2.0-or-later

// a small program for tests to start and stop in place of the real ones, which hold locks and
// capture the screen. what it does is chosen by its first argument:
//   exit <code>                ends at once with that code
//   sleep                      runs until it is ended (or a minute passes, so none are left over)
//   report <file> <args...>    writes its current folder and the other arguments to the file
//   spawn <file>               starts a sleeping copy that ends with it, writes the copy's pid
//                              to the file, then waits to be ended
//   tone <helpers>             plays a tone too quiet and high to hear for 10 s, from a copy that is
//                              started by a copy, and so on, by that many steps
//   leave-tone                 starts a copy that plays the tone and outlives it, then ends at once
//   play-and-start <tone or silence> <program> <args...>
//                              plays that for 12 s, and starts the program after 4, which ends with it
//   window                     shows a window of one color behind all others, and another one when
//                              it is asked to (see test_window.hpp), until it is ended

#include "platform/process.hpp"
#include "platform/sound_player.hpp"
#include "test_tone.hpp"
#include "test_window.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

// the next window of the program opens as the first one closes, as in a game that changes its
// display mode
LRESULT CALLBACK on_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam);

// opens a 4:3 window behind all others. it takes no focus, and its hidden owner keeps it out of the
// taskbar
void open_window(const wchar_t* title, COLORREF color)
{
    static const HWND owner = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    WNDCLASSW type{};
    type.lpfnWndProc = &on_message;
    type.hInstance = ::GetModuleHandleW(nullptr);
    type.hbrBackground = ::CreateSolidBrush(color);
    type.lpszClassName = title;
    ::RegisterClassW(&type);
    const HWND window = ::CreateWindowExW(WS_EX_NOACTIVATE, title, title, WS_POPUP, 80, 80, 400, 300, owner, nullptr,
                                          type.hInstance, nullptr);
    ::SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

LRESULT CALLBACK on_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == sentiment::test::kOpenNextWindow) {
        ::DestroyWindow(window);
        // the signs in it are the ones libobs sets a window's names apart with
        open_window(L"sentiment test: window #2", sentiment::test::kNextWindowColor);
        return 0;
    }
    return ::DefWindowProcW(window, message, wparam, lparam);
}

// runs the window for a minute at most, so none is left over
void show_window()
{
    open_window(L"sentiment test window", sentiment::test::kFirstWindowColor);
    ::SetTimer(nullptr, 0, 60'000, nullptr);
    MSG message{};
    while (::GetMessageW(&message, nullptr, 0, 0) > 0 && (message.message != WM_TIMER || message.hwnd != nullptr)) {
        ::DispatchMessageW(&message);
    }
}

} // namespace

int wmain(int argc, wchar_t* argv[])
{
    namespace platform = sentiment::platform;
    const std::wstring mode = argc > 1 ? argv[1] : L"";
    if (mode == L"exit" && argc > 2) {
        return std::stoi(argv[2]);
    }
    if (mode == L"report" && argc > 2) {
        std::wofstream report{std::filesystem::path{argv[2]}};
        report << std::filesystem::current_path().wstring() << L'\n';
        for (int i = 3; i < argc; ++i) {
            report << argv[i] << L'\n';
        }
        return 0;
    }
    if (mode == L"spawn" && argc > 2) {
        platform::LaunchOptions options;
        options.arguments = {L"sleep"};
        options.end_with_parent = true;
        const auto child = platform::ProcessHandle::start(platform::executable_path(), options);
        std::ofstream{std::filesystem::path{argv[2]}} << child.id();
        std::this_thread::sleep_for(std::chrono::minutes{1});
        return 0;
    }
    if (mode == L"tone" && argc > 2) {
        const std::chrono::seconds length{10};
        const int helpers = std::stoi(argv[2]);
        if (helpers == 0) {
            sentiment::platform::SoundPlayer player{sentiment::test::make_test_tone(length)};
            player.play();
            std::this_thread::sleep_for(length);
            return 0;
        }
        platform::LaunchOptions options;
        options.arguments = {L"tone", std::to_wstring(helpers - 1)};
        options.end_with_parent = true;
        const auto child = platform::ProcessHandle::start(platform::executable_path(), options);
        std::this_thread::sleep_for(length);
        return 0;
    }
    if (mode == L"play-and-start" && argc > 3) {
        std::vector<std::byte> sound = sentiment::test::make_test_tone(std::chrono::seconds{12});
        if (std::wstring{argv[2]} == L"silence") {
            // the samples follow the header
            std::fill(sound.begin() + sentiment::test::kTestToneHeader, sound.end(), std::byte{0});
        }
        sentiment::platform::SoundPlayer player{std::move(sound)};
        player.play();
        std::this_thread::sleep_for(std::chrono::seconds{4});
        platform::LaunchOptions options;
        options.arguments.assign(argv + 4, argv + argc);
        options.end_with_parent = true;
        const auto child = platform::ProcessHandle::start(std::filesystem::path{argv[3]}, options);
        std::this_thread::sleep_for(std::chrono::seconds{8});
        return 0;
    }
    if (mode == L"leave-tone") {
        platform::LaunchOptions options;
        options.arguments = {L"tone", L"0"};
        platform::ProcessHandle::start(platform::executable_path(), options);
        return 0;
    }
    if (mode == L"window") {
        show_window();
        return 0;
    }
    if (mode == L"sleep") {
        std::this_thread::sleep_for(std::chrono::minutes{1});
        return 0;
    }
    return 2;
}

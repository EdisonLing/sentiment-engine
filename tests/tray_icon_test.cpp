// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/tray_icon.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <string>
#include <vector>

namespace {

using sentiment::launcher::TrayIcon;

// handles the messages waiting for this thread
void pump_messages()
{
    MSG message;
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        ::DispatchMessageW(&message);
    }
}

} // namespace

// guards against: "--quit" or a log-off not reaching the launcher, which would leave the engine
// to be killed with a recording open
// expected: a quit request closes only the launcher with that name, and the end of a session is
// passed on as such
// how: make the window and send it what Windows and quit_running_launcher send
TEST(TrayIconTest, PassesOnQuitRequestsAndTheEndOfTheSession)
{
    const std::wstring name = L"Sentiment test launcher " + std::to_wstring(::GetCurrentProcessId());
    std::vector<bool> closes;
    const TrayIcon icon{name, {[] { return std::vector<sentiment::launcher::MenuItem>{}; }, [] {},
                               [&closes](bool session_ending) { closes.push_back(session_ending); }}};

    EXPECT_FALSE(sentiment::launcher::quit_running_launcher(name + L" other"));
    ASSERT_TRUE(sentiment::launcher::quit_running_launcher(name));
    pump_messages();
    EXPECT_EQ(closes, std::vector<bool>{false});

    const HWND window = static_cast<HWND>(icon.native_handle());
    ::SendMessageW(window, WM_ENDSESSION, FALSE, 0);
    EXPECT_EQ(closes.size(), 1u);
    ::SendMessageW(window, WM_ENDSESSION, TRUE, 0);
    EXPECT_EQ(closes, (std::vector<bool>{false, true}));
}

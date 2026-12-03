// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <windows.h>

namespace sentiment::test {

// whether the user's desktop is the one receiving input and showing the screen. while the PC is
// locked the input desktop belongs to the lock screen, so it can't be opened: key presses go
// nowhere and screen capture sees nothing
inline bool desktop_is_interactive()
{
    const HDESK desktop = ::OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    if (desktop == nullptr) {
        return false;
    }
    ::CloseDesktop(desktop);
    return true;
}

} // namespace sentiment::test

// skips the test, instead of failing it, when the PC is locked: the tests that press keys or look
// at the screen can only run on an unlocked desktop
#define SKIP_WITHOUT_INTERACTIVE_DESKTOP()                                                   \
    do {                                                                                     \
        if (!::sentiment::test::desktop_is_interactive()) {                                  \
            GTEST_SKIP() << "the PC is locked: this test needs an unlocked desktop";         \
        }                                                                                    \
    } while (false)

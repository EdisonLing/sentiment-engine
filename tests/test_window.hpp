// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <windows.h>

// what the test program's window looks like and understands, for the tests that capture it
namespace sentiment::test {

// asks the window to close and its program to open the next one
inline constexpr UINT kOpenNextWindow = WM_APP + 1;

// the greys of the two windows, and their brightness in the video (BT.709, 16 to 235)
inline constexpr COLORREF kFirstWindowColor = RGB(200, 200, 200);
inline constexpr int kFirstWindowLuma = 188;
inline constexpr COLORREF kNextWindowColor = RGB(90, 90, 90);
inline constexpr int kNextWindowLuma = 93;

} // namespace sentiment::test

// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <windows.h>

#include <crtdbg.h>
#include <cstdlib>

// guards against: a test program built without the shared entry point, whose failures would wait
// behind a dialog until the timeout
// expected: Windows's and the C runtime's boxes are off while tests run
// how: ask for the current settings; asking changes nothing. only the runtime's settings surely
// fail without the entry point, as whatever runs the tests may pass on its own Windows error mode
TEST(TestMainTest, TurnsFailureDialogsOff)
{
    EXPECT_TRUE(::GetErrorMode() & SEM_FAILCRITICALERRORS);
    EXPECT_TRUE(::GetErrorMode() & SEM_NOGPFAULTERRORBOX);
    EXPECT_EQ(_set_error_mode(_REPORT_ERRMODE), _OUT_TO_STDERR);
#ifdef _DEBUG
    // GoogleTest adds debugger output of its own, so only the window matters
    EXPECT_FALSE(_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_REPORT_MODE) & _CRTDBG_MODE_WNDW);
    EXPECT_FALSE(_CrtSetReportMode(_CRT_ERROR, _CRTDBG_REPORT_MODE) & _CRTDBG_MODE_WNDW);
#endif
}

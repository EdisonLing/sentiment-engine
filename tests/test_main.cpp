// SPDX-License-Identifier: GPL-2.0-or-later

// the entry point of every test program, linked in by sentiment_add_layer_tests: a crash or a
// failed assertion ends the test with text on stderr instead of a dialog that waits for a click

#include <gtest/gtest.h>

#include <windows.h>

#include <crtdbg.h>
#include <cstdlib>

namespace {

// turns off the boxes Windows and the C runtime would put up. programs a test starts inherit the
// Windows part
void report_failures_without_dialogs()
{
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    // assert() and abort()
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    // the debug runtime's own checks, such as the standard library's; nothing in release
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        static_cast<void>(kind);
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
}

} // namespace

// set up before any test, or anything a test file does while listing them
int main(int argc, char** argv)
{
    report_failures_without_dialogs();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

// SPDX-License-Identifier: GPL-2.0-or-later

// a small program for tests to start and stop in place of the real ones, which hold locks and
// capture the screen. what it does is chosen by its first argument:
//   exit <code>                ends at once with that code
//   sleep                      runs until it is ended (or a minute passes, so none are left over)
//   report <file> <args...>    writes its current folder and the other arguments to the file
//   spawn <file>               starts a sleeping copy that ends with it, writes the copy's pid
//                              to the file, then waits to be ended

#include "platform/process.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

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
    if (mode == L"sleep") {
        std::this_thread::sleep_for(std::chrono::minutes{1});
        return 0;
    }
    return 2;
}

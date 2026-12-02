// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/filesystem.hpp"

#include <windows.h>
#include <shlobj.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <system_error>
#include <thread>

namespace sentiment::platform {

namespace {

// asks the shell for the known folder; the path buffer is ours to free
std::filesystem::path known_folder(const KNOWNFOLDERID& id)
{
    PWSTR raw = nullptr;
    const HRESULT result = ::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw);
    // the buffer must be freed even when the call fails
    const std::unique_ptr<wchar_t, decltype(&::CoTaskMemFree)> owner{raw, &::CoTaskMemFree};
    if (FAILED(result)) {
        throw std::system_error{result, std::system_category(), "SHGetKnownFolderPath"};
    }
    return std::filesystem::path{raw};
}

} // namespace

// the shell's local app data folder
std::filesystem::path local_app_data_dir()
{
    return known_folder(FOLDERID_LocalAppData);
}

// the shell's videos folder
std::filesystem::path videos_dir()
{
    return known_folder(FOLDERID_Videos);
}

// MoveFileExW with REPLACE_EXISTING is an atomic rename on the same volume
void replace_file(const std::filesystem::path& from, const std::filesystem::path& to)
{
    constexpr int kAttempts = 10;
    constexpr auto kRetryDelay = std::chrono::milliseconds{20};

    for (int attempt = 1;; ++attempt) {
        if (::MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            return;
        }
        const DWORD error = ::GetLastError();
        // a reader that opened to without delete sharing blocks the replace until it closes
        const bool busy = error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION;
        if (!busy || attempt == kAttempts) {
            throw std::system_error{static_cast<int>(error), std::system_category(), "MoveFileExW"};
        }
        std::this_thread::sleep_for(kRetryDelay);
    }
}

} // namespace sentiment::platform

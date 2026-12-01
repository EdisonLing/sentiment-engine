// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/instance_lock.hpp"

#include <windows.h>

#include <string>
#include <system_error>

namespace sentiment::platform {

namespace {

// converts UTF-8 to the UTF-16 that Windows APIs take
std::wstring to_wide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int size = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (size == 0) {
        throw std::system_error{static_cast<int>(::GetLastError()), std::system_category(),
                                "MultiByteToWideChar"};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                          static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

} // namespace

// opens (or creates) the named mutex and tries to own it without waiting
InstanceLock::InstanceLock(const std::string& name)
{
    // Local\ scopes the name to this user's logon session
    const std::wstring full_name = L"Local\\" + to_wide(name);
    HANDLE handle = ::CreateMutexW(nullptr, FALSE, full_name.c_str());
    if (handle == nullptr) {
        throw std::system_error{static_cast<int>(::GetLastError()), std::system_category(),
                                "CreateMutexW"};
    }

    const DWORD result = ::WaitForSingleObject(handle, 0);
    if (result == WAIT_FAILED) {
        const auto error = static_cast<int>(::GetLastError());
        ::CloseHandle(handle);
        throw std::system_error{error, std::system_category(), "WaitForSingleObject"};
    }

    handle_ = handle;
    // abandoned means the previous holder crashed; the lock is ours now
    acquired_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
}

// releases ownership if held, then closes the handle
InstanceLock::~InstanceLock()
{
    if (acquired_) {
        ::ReleaseMutex(handle_);
    }
    ::CloseHandle(handle_);
}

// true if this object holds the lock
bool InstanceLock::acquired() const
{
    return acquired_;
}

} // namespace sentiment::platform

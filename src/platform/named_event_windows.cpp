// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/named_event.hpp"

#include <windows.h>

#include <string>
#include <system_error>

namespace sentiment::platform {

namespace {

// the name Windows uses: UTF-16, in this user's session
std::wstring full_name(const std::string& name)
{
    return L"Local\\" + std::wstring{name.begin(), name.end()};
}

} // namespace

// raised by hand, so it stays raised
NamedEvent::NamedEvent(const std::string& name)
{
    handle_ = ::CreateEventW(nullptr, TRUE, FALSE, full_name(name).c_str());
    if (handle_ == nullptr) {
        throw std::system_error{static_cast<int>(::GetLastError()), std::system_category(), "CreateEventW"};
    }
}

// the event ends with its last handle
NamedEvent::~NamedEvent()
{
    ::CloseHandle(handle_);
}

// a zero wait only looks
bool NamedEvent::raised() const
{
    return ::WaitForSingleObject(handle_, 0) == WAIT_OBJECT_0;
}

// opens an existing event only, so asking never makes one that nobody will look at
bool raise_named_event(const std::string& name)
{
    const HANDLE handle = ::OpenEventW(EVENT_MODIFY_STATE, FALSE, full_name(name).c_str());
    if (handle == nullptr) {
        return false;
    }
    const bool raised = ::SetEvent(handle) != FALSE;
    ::CloseHandle(handle);
    return raised;
}

} // namespace sentiment::platform

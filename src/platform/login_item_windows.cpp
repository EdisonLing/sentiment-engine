// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/login_item.hpp"

#include <windows.h>

#include <system_error>
#include <utility>

namespace sentiment::platform {

namespace {

// the command stored for a program: its path in quotes, so spaces don't split it
std::wstring command_for(const std::filesystem::path& program)
{
    return L"\"" + program.native() + L"\"";
}

// throws if a registry call failed
void check(LSTATUS status, const char* call)
{
    if (status != ERROR_SUCCESS) {
        throw std::system_error{static_cast<int>(status), std::system_category(), call};
    }
}

} // namespace

// only keeps where to look
LoginItem::LoginItem(std::wstring name, std::wstring key)
    : name_{std::move(name)}
    , key_{std::move(key)}
{
}

// a missing key or value means it isn't set
bool LoginItem::starts(const std::filesystem::path& program) const
{
    DWORD bytes = 0;
    if (::RegGetValueW(HKEY_CURRENT_USER, key_.c_str(), name_.c_str(), RRF_RT_REG_SZ, nullptr, nullptr, &bytes) !=
        ERROR_SUCCESS) {
        return false;
    }
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (::RegGetValueW(HKEY_CURRENT_USER, key_.c_str(), name_.c_str(), RRF_RT_REG_SZ, nullptr, value.data(),
                       &bytes) != ERROR_SUCCESS) {
        return false;
    }
    value.resize(value.find(L'\0'));
    return value == command_for(program);
}

// creates the key if it isn't there
void LoginItem::enable(const std::filesystem::path& program)
{
    const std::wstring command = command_for(program);
    check(::RegSetKeyValueW(HKEY_CURRENT_USER, key_.c_str(), name_.c_str(), REG_SZ, command.c_str(),
                            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))),
          "RegSetKeyValueW");
}

// removing what isn't there is already done
void LoginItem::disable()
{
    const LSTATUS status = ::RegDeleteKeyValueW(HKEY_CURRENT_USER, key_.c_str(), name_.c_str());
    if (status != ERROR_FILE_NOT_FOUND) {
        check(status, "RegDeleteKeyValueW");
    }
}

} // namespace sentiment::platform

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <string>

namespace sentiment::platform {

// where Windows keeps the programs it starts when this user logs in, under HKEY_CURRENT_USER
inline constexpr const wchar_t* kLoginItemsKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// whether a program starts when this user logs in; per user, so no admin rights are needed
class LoginItem {
public:
    // the entry called name. key is where entries are kept; tests use one of their own
    explicit LoginItem(std::wstring name, std::wstring key = kLoginItemsKey);

    // true if the entry starts this program
    bool starts(const std::filesystem::path& program) const;

    // makes program start at login; throws std::system_error if Windows refuses
    void enable(const std::filesystem::path& program);

    // removes the entry; does nothing if there is none. throws std::system_error if Windows
    // refuses
    void disable();

private:
    std::wstring name_;
    std::wstring key_;
};

} // namespace sentiment::platform

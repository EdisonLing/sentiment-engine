// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/secure_random.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <cstddef>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace sentiment::platform {

// fills a buffer from the system random generator and hex-encodes it
std::string secure_random_hex(std::size_t bytes)
{
    if (bytes == 0) {
        return {};
    }
    if (bytes > std::numeric_limits<ULONG>::max()) {
        throw std::length_error{"secure_random_hex: too many bytes"};
    }

    std::vector<unsigned char> buffer(bytes);
    const NTSTATUS status = ::BCryptGenRandom(nullptr, buffer.data(), static_cast<ULONG>(bytes),
                                              BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    // NTSTATUS is not a GetLastError code, so it can't go through std::system_category
    if (!BCRYPT_SUCCESS(status)) {
        throw std::runtime_error{
            std::format("BCryptGenRandom failed: {:#010x}", static_cast<unsigned long>(status))};
    }

    constexpr char kDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes * 2);
    for (const unsigned char byte : buffer) {
        hex.push_back(kDigits[byte >> 4]);
        hex.push_back(kDigits[byte & 0x0F]);
    }
    return hex;
}

} // namespace sentiment::platform

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <string>

namespace sentiment::platform {

// returns bytes from the OS cryptographic random generator as lowercase hex, two characters
// per byte; for secrets like auth tokens
std::string secure_random_hex(std::size_t bytes);

} // namespace sentiment::platform

// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/secure_random.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

using sentiment::platform::secure_random_hex;

TEST(SecureRandom, ReturnsTwoHexDigitsPerByte)
{
    EXPECT_EQ(secure_random_hex(32).size(), 64u);
}

TEST(SecureRandom, ReturnsOnlyLowercaseHex)
{
    const std::string hex = secure_random_hex(64);
    EXPECT_TRUE(std::all_of(hex.begin(), hex.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    })) << hex;
}

TEST(SecureRandom, ReturnsEmptyForZeroBytes)
{
    EXPECT_TRUE(secure_random_hex(0).empty());
}

// guards against: a fixed or reused token that any local program could guess
// expected: every call returns a new value
// how: two 32-byte values colliding by chance is practically impossible, so any match is a bug
TEST(SecureRandom, ReturnsDifferentValuesEachCall)
{
    EXPECT_NE(secure_random_hex(32), secure_random_hex(32));
}

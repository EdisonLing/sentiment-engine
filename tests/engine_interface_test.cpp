// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/engine.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <type_traits>

using sentiment::core::Engine;
using sentiment::core::EngineErrc;
using sentiment::core::EngineError;
using sentiment::core::EngineListener;

// backends are used through Engine pointers and deleted through them, and an engine owns capture
// resources, so a copy would mean two owners
static_assert(std::is_abstract_v<Engine>);
static_assert(std::has_virtual_destructor_v<Engine>);
static_assert(!std::is_copy_constructible_v<Engine>);
static_assert(!std::is_copy_assignable_v<Engine>);
static_assert(std::has_virtual_destructor_v<EngineListener>);

// guards against: the Translator mapping an engine failure to the wrong protocol code or message
// expected: an EngineError keeps the code and the user-facing message it was thrown with
// how: throw one, catch it as std::runtime_error like a generic handler would, and check both
TEST(EngineErrorTest, KeepsCodeAndMessage)
{
    try {
        throw EngineError{EngineErrc::start_failed, "encoder not available"};
    } catch (const std::runtime_error& error) {
        const auto* engine_error = dynamic_cast<const EngineError*>(&error);
        ASSERT_NE(engine_error, nullptr);
        EXPECT_EQ(engine_error->code(), EngineErrc::start_failed);
        EXPECT_STREQ(engine_error->what(), "encoder not available");
    }
}

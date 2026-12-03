// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/scoped_listener.hpp"

#include "core/event_fan_out.hpp"
#include "fake_engine.hpp"

#include <gtest/gtest.h>

#include <stdexcept>

namespace {

using sentiment::core::EventFanOut;
using sentiment::core::ScopedListener;

// guards against: an engine keeping a pointer to a listener that an exception has destroyed, which
// it would call while finishing its outputs
// expected: the listener is set for the scope, and the other one is back however the scope ends
// how: leave the scope by an exception
TEST(ScopedListenerTest, HandsTheEngineBackWhenTheScopeIsLeftByAnException)
{
    sentiment::test::FakeEngine engine;
    EventFanOut console{{}};
    EventFanOut events{{}};
    engine.set_listener(&console);
    try {
        const ScopedListener scope{engine, events, &console};
        EXPECT_EQ(engine.listener, &events);
        throw std::runtime_error{"startup failed"};
    } catch (const std::runtime_error&) {
    }
    EXPECT_EQ(engine.listener, &console);
}

} // namespace

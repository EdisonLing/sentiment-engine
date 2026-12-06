// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/named_event.hpp"

#include <gtest/gtest.h>

#include <string>

#include <windows.h>

namespace {

using sentiment::platform::NamedEvent;
using sentiment::platform::raise_named_event;

// a name no other test or run shares
std::string unique_name()
{
    return "Sentiment.Test.NamedEvent." + std::to_string(::GetCurrentProcessId());
}

} // namespace

// guards against: asking that reaches nobody, or that makes an event no program will look at
// expected: raising works only once the event exists, and the holder then sees it raised
// how: raise before and after creating it
TEST(NamedEventTest, IsRaisedByAnotherHandleOnceItExists)
{
    const std::string name = unique_name();
    EXPECT_FALSE(raise_named_event(name));
    {
        const NamedEvent event{name};
        EXPECT_FALSE(event.raised());
        EXPECT_TRUE(raise_named_event(name));
        EXPECT_TRUE(event.raised());
        EXPECT_TRUE(event.raised());
    }
    EXPECT_FALSE(raise_named_event(name));
}

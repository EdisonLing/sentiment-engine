#include "platform/process.hpp"

#include <gtest/gtest.h>

#include <windows.h>

using sentiment::platform::current_process_id;

TEST(CurrentProcessId, MatchesOsProcessId)
{
    EXPECT_EQ(current_process_id(), ::GetCurrentProcessId());
}

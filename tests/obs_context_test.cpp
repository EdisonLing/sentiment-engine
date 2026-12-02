// SPDX-License-Identifier: GPL-2.0-or-later

#include "log_capture.hpp"
#include "obs/obs_context.hpp"
#include "platform/process.hpp"

#include <gtest/gtest.h>
#include <obs.h>
#include <util/bmem.h>

#include <filesystem>
#include <stdexcept>

using sentiment::obs::ObsContext;
using sentiment::obs::VideoSettings;
using sentiment::test::LogCapture;

// guards against: the engine starting without a plugin it needs (e.g. a trimmed or missing plugin
// stopping libobs from loading the rest), which would only show up when the user arms the buffer
// expected: startup succeeds, which means every required output, encoder and source type exists
// how: start libobs from the staged runtime; the constructor throws if a required type is missing
TEST(ObsContextTest, StartsWithRequiredTypes)
{
    {
        const ObsContext context{VideoSettings{}};
        EXPECT_TRUE(obs_initialized());
    }
    EXPECT_FALSE(obs_initialized());
}

TEST(ObsContextTest, SetsWorkingDirectoryToExecutableFolder)
{
    const ObsContext context{VideoSettings{}};
    EXPECT_EQ(std::filesystem::current_path(), sentiment::platform::executable_path().parent_path());
}

// guards against: two parts of the engine starting libobs, whose state is global, and tearing it
// down under each other
// expected: a second context throws while the first exists
// how: construct one inside the lifetime of another
TEST(ObsContextTest, RejectsSecondContext)
{
    const ObsContext context{VideoSettings{}};
    EXPECT_THROW(ObsContext{VideoSettings{}}, std::logic_error);
    EXPECT_TRUE(obs_initialized());
}

// XXX(win-capture-hook-thread-joined-once): goes with the one-start-per-process workaround; drop it with the workaround
// guards against: libobs being started a second time in a process, which crashes. its win-capture
// plugin joins its start-up thread only the first time, so a later context can end while that
// thread still reads the module data libobs just freed (an access violation in
// obs_find_module_file, a few runs in 100)
// expected: a context after a finished one throws instead of starting libobs
// how: start and stop a context, then try to start another
TEST(ObsContextTest, RefusesToStartAgainAfterShutdown)
{
    { const ObsContext first{VideoSettings{}}; }
    EXPECT_THROW(ObsContext{VideoSettings{}}, std::logic_error);
    EXPECT_FALSE(obs_initialized());
}

// guards against: losing libobs's shutdown log, which is where it reports leaked objects
// expected: lines libobs logs while shutting down still reach the handler
// how: look for the line obs_shutdown logs as it frees its data
TEST(ObsContextTest, ForwardsLogLinesUntilShutdownEnds)
{
    LogCapture log;
    { const ObsContext context{VideoSettings{}, log.handler()}; }
    EXPECT_TRUE(log.contains("Freeing OBS context data"));
}

// guards against: libobs objects or memory leaking past shutdown. libobs destroys objects that
// are still alive and only logs them, and leaks of its other memory only show in its counter
// expected: shutdown logs no "were remaining" line and leaves libobs's allocation count where it
// was before startup
// how: capture the shutdown log and compare bnum_allocs() before and after a context
TEST(ObsContextTest, ShutdownLeavesNothingBehind)
{
    const long allocations_before = bnum_allocs();
    LogCapture log;
    {
        const ObsContext context{VideoSettings{}, log.handler()};
        obs_source_t* source = obs_source_create("monitor_capture", "leak check", nullptr, nullptr);
        ASSERT_NE(source, nullptr);
        obs_source_release(source);
    }
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

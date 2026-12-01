// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_context.hpp"
#include "platform/process.hpp"

#include <gtest/gtest.h>
#include <obs.h>
#include <util/bmem.h>

#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using sentiment::obs::ObsContext;
using sentiment::obs::VideoSettings;

namespace {

// keeps every libobs log line; libobs logs from its own threads, so lines are locked
class LogCapture {
public:
    // a handler for ObsContext that appends to this capture
    sentiment::obs::LogHandler handler()
    {
        return [this](int, std::string_view message) {
            const std::scoped_lock lock{mutex_};
            lines_.emplace_back(message);
        };
    }

    // true if any line contains text
    bool contains(std::string_view text) const
    {
        const std::scoped_lock lock{mutex_};
        for (const std::string& line : lines_) {
            if (line.find(text) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::string> lines_;
};

} // namespace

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

// guards against: the engine being unable to restart capture (e.g. after a settings change)
// without restarting the process
// expected: libobs starts again after a clean shutdown
// how: start, stop and start a context in one process
TEST(ObsContextTest, RestartsAfterShutdown)
{
    { const ObsContext first{VideoSettings{}}; }
    const ObsContext second{VideoSettings{}};
    EXPECT_TRUE(obs_initialized());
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

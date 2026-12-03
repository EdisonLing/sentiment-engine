// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/program_supervisor.hpp"
#include "platform/process.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::launcher::Clock;
using sentiment::launcher::Program;
using sentiment::launcher::ProgramState;
using sentiment::launcher::ProgramSupervisor;

const Clock::time_point kStart{1000s};

// a program the test ends, and that records what was asked of it
class FakeProgram : public Program {
public:
    void start() override
    {
        ++starts;
        code.reset();
        if (cannot_start) {
            throw std::runtime_error{"not there"};
        }
    }
    std::optional<std::uint32_t> exit_code() override { return code; }
    bool request_stop() noexcept override
    {
        ++stop_requests;
        return accepts_stop;
    }
    void terminate() noexcept override { ++terminations; }

    int starts = 0;
    int stop_requests = 0;
    int terminations = 0;
    bool cannot_start = false;
    bool accepts_stop = true;
    std::optional<std::uint32_t> code;
};

class ProgramSupervisorTest : public ::testing::Test {
protected:
    FakeProgram program_;
    std::vector<std::string> reports_;
    ProgramSupervisor supervisor_{"the engine", program_, 10s,
                                  [this](const std::string& message) { reports_.push_back(message); }};
};

} // namespace

TEST_F(ProgramSupervisorTest, StartsOnceAndLeavesARunningProgramAlone)
{
    supervisor_.start(kStart);
    supervisor_.start(kStart);
    supervisor_.update(kStart + 1h);
    EXPECT_EQ(program_.starts, 1);
    EXPECT_EQ(supervisor_.state(), ProgramState::running);
}

TEST_F(ProgramSupervisorTest, RestartsACrashedProgramAfterTheDelay)
{
    supervisor_.start(kStart);
    program_.code = 1;
    supervisor_.update(kStart + 5s);
    EXPECT_EQ(supervisor_.state(), ProgramState::restarting);
    supervisor_.update(kStart + 5999ms);
    EXPECT_EQ(program_.starts, 1);
    supervisor_.update(kStart + 6s);
    EXPECT_EQ(program_.starts, 2);
    EXPECT_EQ(supervisor_.state(), ProgramState::running);
    ASSERT_EQ(reports_.size(), 1u);
}

// guards against: an endless crash loop, and a give-up the user never hears about
// expected: after three restarts the program is left failed with a report; asking to start again
// gives it a new set of tries
// how: end the program right after every start
TEST_F(ProgramSupervisorTest, GivesUpOnAProgramThatKeepsCrashingUntilAskedAgain)
{
    supervisor_.start(kStart);
    Clock::time_point now = kStart;
    for (int i = 0; i < 20; ++i) {
        now += 10s;
        program_.code = 1;
        supervisor_.update(now);
        now += 10s;
        supervisor_.update(now);
    }
    EXPECT_EQ(supervisor_.state(), ProgramState::failed);
    EXPECT_EQ(program_.starts, 4);
    EXPECT_NE(reports_.back().find("giving up"), std::string::npos);

    supervisor_.start(now);
    EXPECT_EQ(program_.starts, 5);
    program_.code = 1;
    supervisor_.update(now);
    EXPECT_EQ(supervisor_.state(), ProgramState::restarting);
}

TEST_F(ProgramSupervisorTest, TreatsAProgramThatCannotStartLikeACrash)
{
    program_.cannot_start = true;
    supervisor_.start(kStart);
    EXPECT_EQ(supervisor_.state(), ProgramState::restarting);
    EXPECT_NE(reports_.back().find("not there"), std::string::npos);
}

// someone ran "sentiment-ctl stop" or closed it: bringing it back would fight the user
TEST_F(ProgramSupervisorTest, LeavesAProgramThatEndedWithSuccessStopped)
{
    supervisor_.start(kStart);
    program_.code = 0;
    supervisor_.update(kStart + 1s);
    supervisor_.update(kStart + 1h);
    EXPECT_EQ(supervisor_.state(), ProgramState::stopped);
    EXPECT_EQ(program_.starts, 1);
    EXPECT_TRUE(reports_.empty());
}

TEST_F(ProgramSupervisorTest, DoesNotRetryAProgramThatIsAlreadyRunningElsewhere)
{
    supervisor_.start(kStart);
    program_.code = sentiment::platform::kAlreadyRunningExitCode;
    supervisor_.update(kStart + 1s);
    supervisor_.update(kStart + 1h);
    EXPECT_EQ(supervisor_.state(), ProgramState::failed);
    EXPECT_EQ(program_.starts, 1);
}

// a typo in the settings file: retrying would only bury the reason under restart messages
TEST_F(ProgramSupervisorTest, DoesNotRetryAProgramWithUnusableSettings)
{
    supervisor_.start(kStart);
    program_.code = sentiment::platform::kUnusableSettingsExitCode;
    supervisor_.update(kStart + 1s);
    supervisor_.update(kStart + 1h);
    EXPECT_EQ(supervisor_.state(), ProgramState::failed);
    EXPECT_EQ(program_.starts, 1);
    ASSERT_EQ(reports_.size(), 1u);
    EXPECT_NE(reports_[0].find("settings file"), std::string::npos);
}

// guards against: a requested stop being taken for a crash, or a recording cut off by ending the
// program too soon, or a hung one never ending
// expected: the program is asked first and ended by force only after the timeout; however it then
// ends it stays stopped
// how: ask for a stop and move the clock up to and past the timeout
TEST_F(ProgramSupervisorTest, AsksToStopAndForcesItOnlyAfterTheTimeout)
{
    supervisor_.start(kStart);
    supervisor_.stop(kStart);
    EXPECT_EQ(program_.stop_requests, 1);
    supervisor_.update(kStart + 9999ms);
    EXPECT_EQ(program_.terminations, 0);
    EXPECT_EQ(supervisor_.state(), ProgramState::stopping);
    supervisor_.update(kStart + 10s);
    EXPECT_EQ(program_.terminations, 1);
    program_.code = 1;
    supervisor_.update(kStart + 11s);
    EXPECT_EQ(supervisor_.state(), ProgramState::stopped);
    supervisor_.update(kStart + 1h);
    EXPECT_EQ(program_.starts, 1);
}

// an engine still starting up can't be asked yet; it must be asked again, not ended
TEST_F(ProgramSupervisorTest, AsksAgainUntilTheStopRequestGetsThrough)
{
    program_.accepts_stop = false;
    supervisor_.start(kStart);
    supervisor_.stop(kStart);
    supervisor_.update(kStart + 999ms);
    EXPECT_EQ(program_.stop_requests, 1);
    supervisor_.update(kStart + 1s);
    EXPECT_EQ(program_.stop_requests, 2);
    program_.accepts_stop = true;
    supervisor_.update(kStart + 2s);
    supervisor_.update(kStart + 5s);
    EXPECT_EQ(program_.stop_requests, 3);
    EXPECT_EQ(program_.terminations, 0);
}

TEST_F(ProgramSupervisorTest, CancelsAPendingRestartWhenStopped)
{
    supervisor_.start(kStart);
    program_.code = 1;
    supervisor_.update(kStart);
    supervisor_.stop(kStart);
    supervisor_.update(kStart + 1h);
    EXPECT_EQ(program_.starts, 1);
    EXPECT_EQ(program_.stop_requests, 0);
    EXPECT_EQ(supervisor_.state(), ProgramState::stopped);
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_engine.hpp"
#include "ctl/control.hpp"
#include "ipc/discovery.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "temp_directory.hpp"
#include "test_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <gtest/gtest.h>

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <atomic>
#include <chrono>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace net = boost::asio;
using tcp = net::ip::tcp;
using sentiment::ctl::run_command;
using sentiment::ipc::DiscoveryInfo;
using sentiment::test::TempDirectory;

namespace {

// a port nothing listens on: bound once to get a free one, then released
unsigned short closed_port()
{
    net::io_context ioc;
    tcp::acceptor acceptor{ioc, {net::ip::make_address("127.0.0.1"), 0}};
    return acceptor.local_endpoint().port();
}

// runs sentiment-ctl commands against a discovery file in a temp folder
class ControlTest : public ::testing::Test {
protected:
    // runs command and keeps what it printed
    int run(std::string_view command)
    {
        return run_command(command, path_, out_, err_);
    }

    // writes a discovery file as an engine would
    void write_discovery(std::uint16_t port, std::string token, std::uint32_t pid)
    {
        files_.push_back(std::make_unique<sentiment::ipc::DiscoveryFile>(
            path_, DiscoveryInfo{.port = port, .token = std::move(token), .pid = pid, .protocol = 1}));
    }

    TempDirectory temp_;
    std::filesystem::path path_ = temp_.path() / "engine-dev.json";
    std::vector<std::unique_ptr<sentiment::ipc::DiscoveryFile>> files_;
    std::ostringstream out_;
    std::ostringstream err_;
};

// runs the real translator behind a listener, like the engine, for commands that need a reply
class ControlWithServerTest : public ControlTest {
protected:
    // starts the listener on a background thread
    void SetUp() override
    {
        listener_ = std::make_shared<sentiment::ipc::Listener>(
            server_ioc_, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0},
            std::string{sentiment::test::kTestToken},
            [this](std::string_view message, sentiment::ipc::ReplySender reply) {
                translator_.handle(message, std::move(reply));
            });
        listener_->run();
        server_thread_ = std::jthread{[this] { server_ioc_.run(); }};
    }

    // stops the server loop so the server thread can be joined
    void TearDown() override
    {
        server_ioc_.stop();
    }

    sentiment::test::FakeEngine engine_;
    sentiment::ipc::Translator translator_{engine_, [] {}, {}, {}, nullptr,
                                           [] { return sentiment::core::AppliedSettings{.applied = {"fps"}}; }};
    net::io_context server_ioc_;
    std::shared_ptr<sentiment::ipc::Listener> listener_;
    std::jthread server_thread_;
};

} // namespace

TEST_F(ControlTest, RejectsUnknownCommand)
{
    EXPECT_EQ(run("restart"), 2);
    EXPECT_NE(err_.str().find("usage"), std::string::npos);
}

// guards against: a pre-build "sentiment-ctl stop" failing just because no engine is running
// expected: stop succeeds (exit 0) when there is no discovery file
// how: run stop with no file present
TEST_F(ControlTest, StopSucceedsWhenNotRunning)
{
    EXPECT_EQ(run("stop"), 0);
    EXPECT_NE(out_.str().find("not running"), std::string::npos);
}

TEST_F(ControlTest, PingFailsWhenNotRunning)
{
    EXPECT_EQ(run("ping"), 1);
}

// guards against: waiting on, or blaming, a process that no longer exists
// expected: a file whose pid can't be opened counts as stale, and stop succeeds
// how: a discovery file with pid 0, which can never be opened
TEST_F(ControlTest, StopTreatsDeadPidAsStale)
{
    write_discovery(closed_port(), "token", 0);
    EXPECT_EQ(run("stop"), 0);
    EXPECT_NE(out_.str().find("stale"), std::string::npos);
}

// guards against: a crashed engine's leftover file making stop fail
// expected: a live pid with nothing listening on the port counts as stale, and stop succeeds
// how: a discovery file with this test's own pid and a port nothing listens on
TEST_F(ControlTest, StopTreatsRefusedPortAsStale)
{
    write_discovery(closed_port(), "token", ::GetCurrentProcessId());
    EXPECT_EQ(run("stop"), 0);
    EXPECT_NE(out_.str().find("stale"), std::string::npos);
}

TEST_F(ControlWithServerTest, PingPrintsPong)
{
    write_discovery(listener_->port(), std::string{sentiment::test::kTestToken}, ::GetCurrentProcessId());
    EXPECT_EQ(run("ping"), 0);
    EXPECT_EQ(out_.str(), "\"pong\"\n");
}

// guards against: advising the user to end a process that may not be the engine
// expected: a rejected token is reported as a stale file, without Task Manager advice
// how: a discovery file whose token the listener on its port doesn't accept
TEST_F(ControlWithServerTest, ReportsRejectedTokenAsStale)
{
    write_discovery(listener_->port(), "wrong-token", ::GetCurrentProcessId());
    EXPECT_EQ(run("ping"), 1);
    EXPECT_NE(err_.str().find("stale"), std::string::npos) << err_.str();
    EXPECT_EQ(err_.str().find("Task Manager"), std::string::npos) << err_.str();
}

// guards against: a command that is accepted but reaches the wrong engine call, or prints
// something the user can't read
// expected: each command makes its engine call and prints "ok", or the engine's answer, and exits 0
// how: run each against the real translator over a fake engine and compare the calls and the output
TEST_F(ControlWithServerTest, EngineCommandsMakeTheirCallAndPrintTheAnswer)
{
    write_discovery(listener_->port(), std::string{sentiment::test::kTestToken}, ::GetCurrentProcessId());
    const struct {
        const char* command;
        const char* call;
    } commands[] = {{"arm", "arm_buffer"},
                    {"disarm", "disarm_buffer"},
                    {"save", "save_clip"},
                    {"stop-recording", "stop_recording"}};
    for (const auto& [command, call] : commands) {
        engine_.calls.clear();
        out_.str("");
        EXPECT_EQ(run(command), 0) << command;
        EXPECT_EQ(engine_.calls, std::vector<std::string>{call}) << command;
        EXPECT_EQ(out_.str(), "ok\n") << command;
    }

    out_.str("");
    EXPECT_EQ(run("start-recording"), 0);
    EXPECT_EQ(out_.str(), "{\"path\":\"C:\\\\Videos\\\\recording.mp4\"}\n");

    out_.str("");
    EXPECT_EQ(run("apply-settings"), 0);
    EXPECT_EQ(out_.str(), "{\"applied\":[\"fps\"],\"waiting\":[],\"needs_restart\":[],\"problems\":[],\"buffer_restarted\":false}\n");

    out_.str("");
    engine_.clip_page = {{{"C:\\c.mp4", std::chrono::milliseconds{1500}, {}}}, 1};
    EXPECT_EQ(run("clips"), 0);
    EXPECT_EQ(out_.str(), "{\"clips\":[{\"path\":\"C:\\\\c.mp4\",\"duration_ms\":1500,\"date\":\"1970-01-01T00:00:00Z\"}],\"total\":1}\n");

    out_.str("");
    engine_.engine_status = {sentiment::core::OutputState::active, sentiment::core::OutputState::stopped, false};
    EXPECT_EQ(run("status"), 0);
    EXPECT_EQ(out_.str(), "{\"buffer\":\"active\",\"recording\":\"stopped\",\"saving_clip\":false,\"monitor\":null,\"monitor_stand_in\":false,\"desktop_audio\":\"\",\"microphone\":\"\",\"desktop_audio_stand_in\":false,\"microphone_stand_in\":false,\"target\":null,\"buffer_waiting\":false,\"encoder_behind\":false,\"encoder_behind_cause\":null}\n");
}

// guards against: an engine refusal looking like success, or hiding why it was refused
// expected: the refusal's message and code are printed to the error stream and the exit code is 1
// how: make the fake engine refuse a save because the buffer isn't armed
TEST_F(ControlWithServerTest, ShowsWhyTheEngineRefusedACommand)
{
    write_discovery(listener_->port(), std::string{sentiment::test::kTestToken}, ::GetCurrentProcessId());
    engine_.failure = sentiment::core::EngineError{sentiment::core::EngineErrc::not_armed, "the buffer isn't armed"};
    EXPECT_EQ(run("save"), 1);
    EXPECT_NE(err_.str().find("the buffer isn't armed"), std::string::npos) << err_.str();
    EXPECT_NE(err_.str().find("11002"), std::string::npos) << err_.str();
}

// guards against: stop cutting a recording off, or claiming that it stopped an engine that refused
// expected: the refusal is shown, with what to do about it, and the exit code is 1
// how: ask to stop while the fake engine is recording
TEST_F(ControlWithServerTest, StopSaysWhyARecordingEngineRefuses)
{
    write_discovery(listener_->port(), std::string{sentiment::test::kTestToken}, ::GetCurrentProcessId());
    engine_.engine_status.recording = sentiment::core::OutputState::active;
    EXPECT_EQ(run("stop"), 1);
    EXPECT_NE(err_.str().find("a recording is running; stop it first"), std::string::npos) << err_.str();
    EXPECT_NE(err_.str().find("10001"), std::string::npos) << err_.str();
}

TEST_F(ControlTest, EngineCommandsFailWhenNotRunning)
{
    for (const char* command : {"status", "arm", "save", "start-recording"}) {
        out_.str("");
        EXPECT_EQ(run(command), 1) << command;
        EXPECT_NE(out_.str().find("not running"), std::string::npos) << command;
    }
}

TEST_F(ControlTest, UsageListsEveryCommand)
{
    EXPECT_EQ(run("nonsense"), 2);
    for (const char* command : {"ping", "stop", "status", "arm", "disarm", "save", "clips", "start-recording", "stop-recording"}) {
        EXPECT_NE(err_.str().find(command), std::string::npos) << command;
    }
}

TEST_F(ControlWithServerTest, WatchPrintsEventsUntilItHasTheNumberAsked)
{
    write_discovery(listener_->port(), std::string{sentiment::test::kTestToken}, 1);
    std::atomic<bool> done = false;
    int result = -1;
    std::jthread watcher{[this, &done, &result] {
        result = sentiment::ctl::watch_events(path_, 2, std::chrono::seconds{10}, out_, err_);
        done = true;
    }};
    // events from before the client connects are not kept, so they are sent until it has enough
    while (!done) {
        listener_->broadcast(R"({"jsonrpc":"2.0","method":"buffer.armed","params":{}})");
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    watcher.join();
    EXPECT_EQ(result, 0) << err_.str();
    const std::string line = R"({"jsonrpc":"2.0","method":"buffer.armed","params":{}})" "\n";
    EXPECT_EQ(out_.str(), line + line);
}

TEST_F(ControlWithServerTest, WatchGivesUpAtTheTimeLimit)
{
    write_discovery(listener_->port(), std::string{sentiment::test::kTestToken}, 1);
    EXPECT_EQ(sentiment::ctl::watch_events(path_, 1, std::chrono::seconds{1}, out_, err_), 1);
    EXPECT_EQ(sentiment::ctl::watch_events(path_, 0, std::chrono::seconds{1}, out_, err_), 0);
    EXPECT_EQ(out_.str(), "");
}

// -1 or 5x being taken as some other number would make a script wait for the wrong thing
TEST_F(ControlTest, WatchRefusesOptionsItCannotRead)
{
    for (const std::vector<std::string_view>& options :
         {std::vector<std::string_view>{"--count", "-1"}, {"--count", "5x"}, {"--timeout", ""},
          {"--timeout", "99999999999"}, {"--count"}, {"--other", "1"}}) {
        EXPECT_EQ(sentiment::ctl::run_watch(options, path_, out_, err_), 2);
    }
    EXPECT_EQ(sentiment::ctl::run_watch({"--count", "1", "--timeout", "1"}, path_, out_, err_), 1);
}

TEST_F(ControlTest, WatchFailsWhenNoEngineIsRunning)
{
    EXPECT_EQ(sentiment::ctl::watch_events(path_, 1, std::chrono::seconds{1}, out_, err_), 1);
    EXPECT_EQ(out_.str(), "not running\n");
}


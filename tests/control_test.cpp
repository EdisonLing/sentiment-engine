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
    sentiment::ipc::Translator translator_{engine_, [] {}};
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

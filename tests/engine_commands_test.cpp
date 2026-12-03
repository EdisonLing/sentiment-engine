// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_engine.hpp"
#include "ipc/discovery.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "launcher/engine_commands.hpp"
#include "temp_directory.hpp"
#include "test_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

using namespace std::chrono_literals;

// the real listener and translator over a fake engine, with a discovery file
class EngineCommandsTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        listener_ = std::make_shared<sentiment::ipc::Listener>(
            ioc_, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0}, std::string{sentiment::test::kTestToken},
            [this](std::string_view message, sentiment::ipc::ReplySender reply) {
                translator_.handle(message, std::move(reply));
            });
        listener_->run();
        file_ = std::make_unique<sentiment::ipc::DiscoveryFile>(
            discovery_, sentiment::ipc::DiscoveryInfo{.port = listener_->port(),
                                                      .token = std::string{sentiment::test::kTestToken},
                                                      .pid = 4242,
                                                      .protocol = 1});
        thread_ = std::jthread{[this] { ioc_.run(); }};
    }

    void TearDown() override { ioc_.stop(); }

    sentiment::test::TempDirectory directory_;
    const std::filesystem::path discovery_ = directory_.path() / "engine.json";
    sentiment::test::FakeEngine engine_;
    std::atomic<int> shutdowns_ = 0;
    sentiment::ipc::Translator translator_{engine_, [this] { ++shutdowns_; }};
    net::io_context ioc_;
    std::shared_ptr<sentiment::ipc::Listener> listener_;
    std::unique_ptr<sentiment::ipc::DiscoveryFile> file_;
    std::jthread thread_;
};

} // namespace

TEST_F(EngineCommandsTest, SendsTheCommandAndReadsThePid)
{
    sentiment::launcher::send_engine_command(discovery_, "engine.shutdown");
    for (int i = 0; i < 200 && shutdowns_ == 0; ++i) {
        std::this_thread::sleep_for(10ms);
    }
    EXPECT_EQ(shutdowns_, 1);
    EXPECT_EQ(sentiment::launcher::discovered_engine_pid(discovery_), 4242u);
}

// guards against: Exit killing a recording once the engine refuses to shut down while recording
// (the protocol's planned busy error)
// expected: a busy answer makes the launcher stop the recording and ask again later
// how: serve an engine that answers shutdown with busy and records what it is asked
TEST(EngineShutdownTest, StopsTheRecordingWhenTheEngineIsBusy)
{
    const sentiment::test::TempDirectory directory;
    const auto discovery = directory.path() / "engine.json";
    net::io_context ioc;
    std::mutex mutex;
    std::vector<std::string> asked;
    auto listener = std::make_shared<sentiment::ipc::Listener>(
        ioc, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0}, std::string{sentiment::test::kTestToken},
        [&](std::string_view message, sentiment::ipc::ReplySender reply) {
            const auto request = boost::json::parse(message);
            const std::string method{request.at("method").as_string()};
            {
                const std::lock_guard lock{mutex};
                asked.push_back(method);
            }
            boost::json::object answer{{"jsonrpc", "2.0"}, {"id", request.at("id")}};
            if (method == "engine.shutdown") {
                answer["error"] = boost::json::object{{"code", 10001}, {"message", "busy"}};
            } else {
                answer["result"] = nullptr;
            }
            reply(boost::json::serialize(answer));
        });
    listener->run();
    const sentiment::ipc::DiscoveryFile file{
        discovery, {.port = listener->port(), .token = std::string{sentiment::test::kTestToken}, .pid = 1, .protocol = 1}};
    std::jthread server{[&ioc] { ioc.run(); }};

    // caught here, so a failure still reaches the stop below and the server thread can be joined
    EXPECT_NO_THROW(EXPECT_FALSE(sentiment::launcher::request_engine_shutdown(discovery)));
    ioc.stop();
    server.join();
    EXPECT_EQ(asked, (std::vector<std::string>{"engine.shutdown", "recording.stop"}));
}

TEST_F(EngineCommandsTest, AcceptedShutdownIsReportedAsSuch)
{
    EXPECT_TRUE(sentiment::launcher::request_engine_shutdown(discovery_));
}

TEST_F(EngineCommandsTest, ReportsNoEngineAsAnErrorAndNoPid)
{
    const auto missing = directory_.path() / "none.json";
    EXPECT_THROW(sentiment::launcher::send_engine_command(missing, "buffer.save"), std::exception);
    EXPECT_FALSE(sentiment::launcher::discovered_engine_pid(missing));
}

TEST_F(EngineCommandsTest, SendsQueuedCommandsAndReportsARefusal)
{
    std::mutex mutex;
    std::string reported;
    {
        sentiment::launcher::CommandSender sender{discovery_, [&](const std::string& message) {
                                                      const std::lock_guard lock{mutex};
                                                      reported = message;
                                                  }};
        sender.send("engine.shutdown");
        sender.send("no.such_command");
        for (int i = 0; i < 500; ++i) {
            std::this_thread::sleep_for(10ms);
            const std::lock_guard lock{mutex};
            if (!reported.empty()) {
                break;
            }
        }
    }
    EXPECT_EQ(shutdowns_, 1);
    EXPECT_NE(reported.find("no.such_command failed"), std::string::npos) << reported;
}

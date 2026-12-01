// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/discovery.hpp"
#include "ipc/json_rpc.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "temp_directory.hpp"
#include "test_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

namespace json = boost::json;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

constexpr std::string_view kPingRequest = R"({"jsonrpc": "2.0", "id": 1, "method": "engine.ping"})";
constexpr std::string_view kPongResponse = R"({"jsonrpc": "2.0", "id": 1, "result": "pong"})";

// runs the server wired to the real translator, the way the engine does
class IpcIntegrationTest : public ::testing::Test {
protected:
    // starts the listener with the translator as its message handler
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

    // shuts the listener down the way the engine does
    sentiment::ipc::Translator translator_{[this] {
        listener_->stop(std::chrono::seconds{5}, [] {});
    }};
    net::io_context server_ioc_;
    std::shared_ptr<sentiment::ipc::Listener> listener_;
    std::jthread server_thread_;
};

} // namespace

TEST_F(IpcIntegrationTest, PingOverWebsocketReturnsPong)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(kPingRequest);
    EXPECT_EQ(json::parse(client.read()), json::parse(kPongResponse));
}

TEST_F(IpcIntegrationTest, UnknownMethodOverWebsocketReturnsError)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(R"({"jsonrpc": "2.0", "id": 2, "method": "engine.missing"})");
    EXPECT_EQ(json::parse(client.read()).at("error").at("code"), sentiment::ipc::kMethodNotFound);
}

// guards against: replies to notifications reaching the client and being mistaken for other replies
// expected: a notification over the websocket gets no reply at all
// how: send a ping notification, then a ping request; the first message read must be the request's reply
TEST_F(IpcIntegrationTest, NotificationOverWebsocketGetsNoReply)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(R"({"jsonrpc": "2.0", "method": "engine.ping"})");
    client.send(kPingRequest);
    EXPECT_EQ(json::parse(client.read()), json::parse(kPongResponse));
}

// guards against: the discovery file and the server disagreeing, leaving clients unable to connect
// expected: a client that knows only the discovery file's contents can connect and talk
// how: publish the running listener's port and token, read them back, connect with what was read
TEST_F(IpcIntegrationTest, ClientConnectsUsingDiscoveryFile)
{
    const sentiment::test::TempDirectory temp;
    const sentiment::ipc::DiscoveryFile file{
        temp.path() / "engine.json",
        {.port = listener_->port(), .token = std::string{sentiment::test::kTestToken}, .pid = 1,
         .protocol = 1}};

    const auto info = sentiment::ipc::read_discovery_file(file.path());
    sentiment::test::TestClient client;
    client.open(info.port, info.token);
    client.send(kPingRequest);
    EXPECT_EQ(json::parse(client.read()), json::parse(kPongResponse));
}

// guards against: the shutdown reply being lost because the engine closed the connection first
// expected: the client gets the shutdown result, then a "going away" close
// how: send engine.shutdown through the real server and read everything that comes back
TEST_F(IpcIntegrationTest, ShutdownRepliesBeforeClosing)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(R"({"jsonrpc": "2.0", "id": 9, "method": "engine.shutdown"})");
    EXPECT_EQ(json::parse(client.read()), json::parse(R"({"jsonrpc": "2.0", "id": 9, "result": null})"));

    boost::beast::error_code ec;
    boost::beast::flat_buffer buffer;
    client.stream().read(buffer, ec);
    EXPECT_EQ(ec, boost::beast::websocket::error::closed);
    EXPECT_EQ(client.stream().reason().code, boost::beast::websocket::close_code::going_away);
}

#include "ipc/discovery.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "temp_directory.hpp"
#include "test_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <thread>

namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

// runs the server wired to the real translator, the way the engine does
class IpcIntegrationTest : public ::testing::Test {
protected:
    // starts the listener with the translator as its message handler
    void SetUp() override
    {
        listener_ = std::make_shared<sentiment::ipc::Listener>(
            server_ioc_, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0},
            std::string{sentiment::test::kTestToken},
            [this](std::string_view message) { return translator_.handle(message); });
        listener_->run();
        server_thread_ = std::jthread{[this] { server_ioc_.run(); }};
    }

    // stops the server loop so the server thread can be joined
    void TearDown() override
    {
        server_ioc_.stop();
    }

    sentiment::ipc::Translator translator_;
    net::io_context server_ioc_;
    std::shared_ptr<sentiment::ipc::Listener> listener_;
    std::jthread server_thread_;
};

} // namespace

TEST_F(IpcIntegrationTest, PingOverWebsocketReturnsPong)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send("ping");
    EXPECT_EQ(client.read(), "pong");
}

TEST_F(IpcIntegrationTest, UnknownCommandOverWebsocketReturnsError)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send("hello");
    EXPECT_EQ(client.read(), "error: unknown command");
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
    client.send("ping");
    EXPECT_EQ(client.read(), "pong");
}

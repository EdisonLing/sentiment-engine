#include "ipc/server.hpp"
#include "test_client.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using sentiment::ipc::MessageHandler;
using sentiment::ipc::Session;

namespace {

// handler that replies with the message itself
std::string echo(std::string_view message)
{
    return std::string{message};
}

// runs one Session on a free port with a websocket client connected to it
class SessionTest : public ::testing::Test {
protected:
    // starts the session with the given handler and completes the client handshake
    void start(MessageHandler handler)
    {
        tcp::acceptor acceptor{server_ioc_, {net::ip::make_address("127.0.0.1"), 0}, /*reuse_addr=*/false};
        client_.connect(acceptor.local_endpoint().port());

        auto session = std::make_shared<Session>(acceptor.accept(), std::move(handler));
        session_ = session;
        session->run();
        server_thread_ = std::jthread{[this] { server_ioc_.run(); }};

        client_.handshake();
    }

    // stops the server loop so the server thread can be joined
    void TearDown() override
    {
        server_ioc_.stop();
    }

    // waits up to a few seconds for the session to be destroyed
    bool wait_for_session_end()
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (!session_.expired() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return session_.expired();
    }

    net::io_context server_ioc_;
    sentiment::test::TestClient client_;
    std::weak_ptr<Session> session_;
    std::jthread server_thread_;
};

} // namespace

TEST_F(SessionTest, RepliesWithHandlerResult)
{
    start([](std::string_view message) { return "reply:" + std::string{message}; });
    client_.send("abc");
    EXPECT_EQ(client_.read(), "reply:abc");
}

TEST_F(SessionTest, PreservesMessageOrder)
{
    start(echo);
    constexpr int kCount = 100;
    for (int i = 0; i < kCount; ++i) {
        client_.send(std::to_string(i));
    }
    for (int i = 0; i < kCount; ++i) {
        EXPECT_EQ(client_.read(), std::to_string(i));
    }
}

TEST_F(SessionTest, DeliversPushedMessages)
{
    start(echo);
    session_.lock()->send("event");
    EXPECT_EQ(client_.read(), "event");
}

TEST_F(SessionTest, RejectsBinaryMessages)
{
    std::atomic<bool> handler_called = false;
    start([&handler_called](std::string_view message) {
        handler_called = true;
        return std::string{message};
    });

    client_.stream().binary(true);
    client_.stream().write(net::buffer(std::string{"abc"}));
    EXPECT_EQ(client_.read(), "error: expected a text message");
    EXPECT_FALSE(handler_called);
}

TEST_F(SessionTest, AcceptsMessageAtSizeLimit)
{
    start([](std::string_view message) { return std::to_string(message.size()); });
    client_.send(std::string(sentiment::ipc::kMaxMessageBytes, 'x'));
    EXPECT_EQ(client_.read(), std::to_string(sentiment::ipc::kMaxMessageBytes));
}

TEST_F(SessionTest, ClosesOnOversizedMessage)
{
    start(echo);
    beast::error_code ec;
    client_.stream().text(true);
    client_.stream().write(net::buffer(std::string(sentiment::ipc::kMaxMessageBytes + 1, 'x')), ec);

    beast::flat_buffer buffer;
    client_.stream().read(buffer, ec);
    EXPECT_EQ(ec, websocket::error::closed);
    EXPECT_EQ(client_.stream().reason().code, websocket::close_code::too_big);
    EXPECT_TRUE(wait_for_session_end());
}

TEST_F(SessionTest, EndsWhenClientCloses)
{
    start(echo);
    client_.stream().close(websocket::close_code::normal);
    EXPECT_TRUE(wait_for_session_end());
}

TEST_F(SessionTest, EndsWhenClientDropsWithoutClosing)
{
    start(echo);
    client_.stream().next_layer().close();
    EXPECT_TRUE(wait_for_session_end());
}

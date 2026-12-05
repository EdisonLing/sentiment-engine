// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/server.hpp"
#include "test_client.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using sentiment::ipc::Listener;
using sentiment::ipc::ReplySender;

namespace {

// runs a Listener with an echo handler on a free port
class ListenerTest : public ::testing::Test {
protected:
    // starts accepting clients on a background thread
    void SetUp() override
    {
        listener_ = std::make_shared<Listener>(
            server_ioc_, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0},
            std::string{sentiment::test::kTestToken},
            [](std::string_view message, const ReplySender& reply) { reply(std::string{message}); });
        listener_->run();
        server_thread_ = std::jthread{[this] {
            server_ioc_.run();
            loop_finished_ = true;
        }};
    }

    // stops the server loop so the server thread can be joined
    void TearDown() override
    {
        server_ioc_.stop();
    }

    // waits up to a few seconds for flag to become true
    static bool wait_for(const std::atomic<bool>& flag)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (!flag && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return flag;
    }

    net::io_context server_ioc_;
    std::shared_ptr<Listener> listener_;
    std::atomic<bool> loop_finished_ = false;
    std::jthread server_thread_;
};

// reads until the server closes the connection and returns the close code it sent
websocket::close_code read_close_code(sentiment::test::TestClient& client)
{
    beast::error_code ec;
    beast::flat_buffer buffer;
    while (!ec) {
        client.stream().read(buffer, ec);
        buffer.consume(buffer.size());
    }
    EXPECT_EQ(ec, websocket::error::closed);
    return static_cast<websocket::close_code>(client.stream().reason().code);
}

} // namespace

TEST_F(ListenerTest, ReportsBoundPort)
{
    EXPECT_NE(listener_->port(), 0);
}

TEST_F(ListenerTest, ServesConnectedClient)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send("hello");
    EXPECT_EQ(client.read(), "hello");
}

// guards against: the accept loop stopping after its first client
// expected: a new client is served after the previous one disconnected
// how: connect, talk and close one client, then connect a second one
TEST_F(ListenerTest, AcceptsAfterClientDisconnects)
{
    {
        sentiment::test::TestClient first;
        first.open(listener_->port());
        first.send("first");
        EXPECT_EQ(first.read(), "first");
        first.stream().close(websocket::close_code::normal);
    }

    sentiment::test::TestClient second;
    second.open(listener_->port());
    second.send("second");
    EXPECT_EQ(second.read(), "second");
}

// guards against: a second listener silently starting on an address that's already ours
// expected: binding an address in use throws
// how: create a second Listener on the first one's exact address and port
TEST_F(ListenerTest, RefusesPortAlreadyInUse)
{
    net::io_context ioc;
    const tcp::endpoint taken{net::ip::make_address("127.0.0.1"), listener_->port()};
    EXPECT_THROW(Listener(ioc, taken, std::string{sentiment::test::kTestToken},
                          [](std::string_view, const ReplySender&) {}),
                 beast::system_error);
}

// guards against: an engine started with an empty token accepting anyone who sends "Bearer "
// expected: constructing a listener with an empty token throws
// how: pass an empty token
TEST_F(ListenerTest, RefusesEmptyToken)
{
    net::io_context ioc;
    EXPECT_THROW(Listener(ioc, {net::ip::make_address("127.0.0.1"), 0}, "",
                          [](std::string_view, const ReplySender&) {}),
                 std::invalid_argument);
}

// guards against: another program sharing our address with SO_REUSEADDR and receiving our clients
// expected: the bind fails; this holds as long as the listener itself doesn't enable address reuse
// how: an "intruder" socket with SO_REUSEADDR tries to bind our exact address and port
TEST_F(ListenerTest, RefusesSharedBindOnSameAddress)
{
    net::io_context ioc;
    tcp::acceptor intruder{ioc};
    intruder.open(tcp::v4());
    intruder.set_option(net::socket_base::reuse_address{true});

    beast::error_code ec;
    intruder.bind({net::ip::make_address("127.0.0.1"), listener_->port()}, ec);
    EXPECT_TRUE(ec) << "another program could bind our address with SO_REUSEADDR";
}

// guards against: a program listening on 0.0.0.0 with our port stealing our clients
// expected: Windows allows that bind, but connections to 127.0.0.1 still reach us (most specific
// address wins)
// how: an intruder binds and listens on 0.0.0.0 with our port; a client must still get our reply
TEST_F(ListenerTest, KeepsClientsWhenPortIsBoundOnAnyAddress)
{
    net::io_context ioc;
    tcp::acceptor intruder{ioc};
    intruder.open(tcp::v4());
    intruder.set_option(net::socket_base::reuse_address{true});

    beast::error_code ec;
    intruder.bind({net::ip::address_v4::any(), listener_->port()}, ec);
    if (!ec) {
        intruder.listen();
    }

    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send("still ours");
    EXPECT_EQ(client.read(), "still ours");
}

// guards against: shutdown hanging because a session or the accept loop keeps the event loop busy
// expected: stop() closes the client with "going away", runs on_stopped and lets the loop return
// how: connect a client that keeps reading, stop, read the close, wait for the loop to finish
TEST_F(ListenerTest, StopClosesClientsAndEndsEventLoop)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.wait_until_served();

    std::atomic<bool> stopped = false;
    listener_->stop(std::chrono::seconds{5}, [&stopped] { stopped = true; });

    EXPECT_EQ(read_close_code(client), websocket::close_code::going_away);
    EXPECT_TRUE(wait_for(stopped));
    EXPECT_TRUE(wait_for(loop_finished_));
}

TEST_F(ListenerTest, StopWithoutClientsEndsEventLoop)
{
    std::atomic<bool> stopped = false;
    listener_->stop(std::chrono::seconds{5}, [&stopped] { stopped = true; });
    EXPECT_TRUE(wait_for(stopped));
    EXPECT_TRUE(wait_for(loop_finished_));
}

TEST_F(ListenerTest, StopRefusesNewClients)
{
    std::atomic<bool> stopped = false;
    listener_->stop(std::chrono::seconds{5}, [&stopped] { stopped = true; });
    ASSERT_TRUE(wait_for(stopped));

    sentiment::test::TestClient client;
    EXPECT_THROW(client.connect(listener_->port()), beast::system_error);
}

// guards against: a frozen client keeping the engine from ever shutting down
// expected: a client that never answers the close frame is dropped when the grace period ends
// how: connect a client that never reads (so never answers), stop with a short grace period
TEST_F(ListenerTest, StopDropsClientThatNeverAnswersClose)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());

    std::atomic<bool> stopped = false;
    listener_->stop(std::chrono::milliseconds{100}, [&stopped] { stopped = true; });
    EXPECT_TRUE(wait_for(stopped));
    EXPECT_TRUE(wait_for(loop_finished_));
}

// guards against: the stop callback running during event loop teardown, after the objects it
// touches (like main's signal_set) are already destroyed
// expected: if the loop is stopped before the sessions finish closing, on_stopped never runs
// how: stop with a long grace period while a client never answers the close, then stop the
// loop and destroy everything; the sessions end inside the io_context's destructor
TEST(ListenerTeardown, StopCallbackNeverRunsAfterLoopIsStopped)
{
    std::atomic<bool> stopped = false;
    {
        net::io_context ioc;
        auto listener = std::make_shared<Listener>(
            ioc, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0},
            std::string{sentiment::test::kTestToken},
            [](std::string_view message, const ReplySender& reply) { reply(std::string{message}); });
        listener->run();
        std::jthread loop{[&ioc] { ioc.run(); }};

        sentiment::test::TestClient client;
        client.open(listener->port());
        client.wait_until_served();
        listener->stop(std::chrono::seconds{30}, [&stopped] { stopped = true; });
        std::this_thread::sleep_for(std::chrono::milliseconds{100});

        ioc.stop();
        loop.join();
    }
    EXPECT_FALSE(stopped);
}

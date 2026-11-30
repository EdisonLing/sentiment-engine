#include "ipc/ping_server.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <gtest/gtest.h>

#include <string>
#include <thread>

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

TEST(HandleMessage, PingRepliesPong)
{
    EXPECT_EQ(sentiment::ipc::handle_message("ping"), "pong");
}

TEST(HandleMessage, UnknownMessageIsEchoed)
{
    EXPECT_EQ(sentiment::ipc::handle_message("hello"), "unknown: hello");
}

// real websocket round trip against a session on a free port
TEST(PingServer, RoundTrip)
{
    net::io_context ioc;
    tcp::acceptor acceptor{ioc, {net::ip::make_address("127.0.0.1"), 0}, /*reuse_addr=*/false};
    const auto port = acceptor.local_endpoint().port();

    std::jthread server{[&acceptor] {
        sentiment::ipc::run_session(acceptor.accept());
    }};

    websocket::stream<tcp::socket> ws{ioc};
    ws.next_layer().connect({net::ip::make_address("127.0.0.1"), port});
    ws.handshake("127.0.0.1", "/");

    ws.text(true);
    ws.write(net::buffer(std::string{"ping"}));

    beast::flat_buffer buffer;
    ws.read(buffer);
    EXPECT_EQ(beast::buffers_to_string(buffer.data()), "pong");

    ws.close(websocket::close_code::normal);
}

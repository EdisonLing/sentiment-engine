// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/server.hpp"
#include "test_client.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using sentiment::ipc::MessageHandler;
using sentiment::ipc::ReplySender;
using sentiment::ipc::Session;

namespace {

// handler that replies with the message itself
void echo(std::string_view message, const ReplySender& reply)
{
    reply(std::string{message});
}

// runs one Session on a free port with a websocket client connected to it
class SessionTest : public ::testing::Test {
protected:
    // starts the session with the given handler and completes the client handshake
    void start(MessageHandler handler)
    {
        serve(std::move(handler));
        client_.handshake();
    }

    // starts an echoing session whose server side is ready to push and close
    void start_serving()
    {
        start(echo);
        client_.wait_until_served();
    }

    // starts the session and connects the client, leaving the handshake to the test
    void serve(MessageHandler handler,
               std::chrono::steady_clock::duration handshake_timeout = sentiment::ipc::kHandshakeTimeout)
    {
        tcp::acceptor acceptor{server_ioc_, {net::ip::make_address("127.0.0.1"), 0}, /*reuse_addr=*/false};
        client_.connect(acceptor.local_endpoint().port());

        auto session = std::make_shared<Session>(acceptor.accept(), std::string{sentiment::test::kTestToken},
                                                 std::move(handler), handshake_timeout);
        session_ = session;
        session->run();
        server_thread_ = std::jthread{[this] { server_ioc_.run(); }};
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

TEST_F(SessionTest, AcceptsHandshakeWithToken)
{
    serve(echo);
    EXPECT_EQ(client_.try_handshake(sentiment::test::kTestToken), http::status::switching_protocols);
}

// guards against: any local program talking to the engine without reading the discovery file
// expected: a handshake without a token gets 401 and the session is freed
// how: send the handshake with no Authorization header
TEST_F(SessionTest, RejectsHandshakeWithoutToken)
{
    serve(echo);
    EXPECT_EQ(client_.try_handshake(std::nullopt), http::status::unauthorized);
    EXPECT_TRUE(wait_for_session_end());
}

TEST_F(SessionTest, RejectsHandshakeWithWrongToken)
{
    serve(echo);
    EXPECT_EQ(client_.try_handshake("wrong-token"), http::status::unauthorized);
    EXPECT_TRUE(wait_for_session_end());
}

// guards against: a web page in the user's browser driving the engine (browsers send Origin)
// expected: a handshake with an Origin header gets 403 even with the right token
// how: send the correct token together with an Origin header
TEST_F(SessionTest, RejectsHandshakeFromBrowser)
{
    serve(echo);
    EXPECT_EQ(client_.try_handshake(sentiment::test::kTestToken, "https://example.com"),
              http::status::forbidden);
    EXPECT_TRUE(wait_for_session_end());
}

// guards against: a client exhausting engine memory with an endless handshake header
// expected: a handshake over kMaxHandshakeBytes is refused and the session is freed
// how: send a token bigger than the limit
// note: Beast's own default limit is also 8 KiB, so this also passes without our header_limit
// call; the call stays to make the limit explicit and keep it if Beast's default ever changes
TEST_F(SessionTest, RejectsOversizedHandshake)
{
    serve(echo);
    const std::string huge_token(sentiment::ipc::kMaxHandshakeBytes + 1, 'x');
    EXPECT_NE(client_.try_handshake(huge_token), http::status::switching_protocols);
    EXPECT_TRUE(wait_for_session_end());
}

// guards against: a program that connects and never sends a handshake holding a session forever
// expected: the session is dropped when the handshake deadline passes
// how: use a short deadline, connect without sending anything, wait for the session to end
TEST_F(SessionTest, EndsWhenClientNeverSendsHandshake)
{
    serve(echo, std::chrono::milliseconds{100});
    EXPECT_TRUE(wait_for_session_end());
}

TEST_F(SessionTest, RepliesWithHandlerResult)
{
    start([](std::string_view message, const ReplySender& reply) {
        reply("reply:" + std::string{message});
    });
    client_.send("abc");
    EXPECT_EQ(client_.read(), "reply:abc");
}

// guards against: lost or reordered replies when writes overlap (only one async_write may run at a time)
// expected: every message is answered, in the order it was sent
// how: send 100 messages before reading any reply, so replies pile up in the write queue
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

// guards against: engine events never reaching the client, or racing the server thread
// expected: send() from a non-server thread delivers a message with no request
// how: call send() from the test thread while the session runs on its own thread
TEST_F(SessionTest, DeliversPushedMessages)
{
    start_serving();
    session_.lock()->send("event");
    EXPECT_EQ(client_.read(), "event");
}

// guards against: replies from slow commands (run on a worker thread) never reaching the client
// expected: a reply sent from another thread after the handler returned is delivered
// how: the handler hands its sender to the test thread, which replies from there
TEST_F(SessionTest, DeliversReplySentFromAnotherThread)
{
    std::promise<ReplySender> handed_over;
    start([&handed_over](std::string_view, ReplySender reply) { handed_over.set_value(std::move(reply)); });
    client_.send("slow");
    handed_over.get_future().get()("done");
    EXPECT_EQ(client_.read(), "done");
}

// guards against: a pending reply keeping a closed session (and its socket) alive, or a late
// reply touching a freed session
// expected: the session is freed while its reply sender is still held, and replying then does
// nothing
// how: keep the sender, close the client, wait for the session to end, then reply
TEST_F(SessionTest, LateReplyAfterCloseIsDropped)
{
    std::promise<ReplySender> handed_over;
    start([&handed_over](std::string_view, ReplySender reply) { handed_over.set_value(std::move(reply)); });
    client_.send("slow");
    const ReplySender reply = handed_over.get_future().get();

    client_.stream().close(websocket::close_code::normal);
    EXPECT_TRUE(wait_for_session_end());
    reply("too late");
}

// guards against: binary data being passed to the handler as if it were a text command
// expected: a binary frame closes the connection with "unsupported data" and the handler never runs
// how: send a binary frame, read the close reason, record whether the handler ran
TEST_F(SessionTest, ClosesOnBinaryMessage)
{
    std::atomic<bool> handler_called = false;
    start([&handler_called](std::string_view message, const ReplySender& reply) {
        handler_called = true;
        reply(std::string{message});
    });

    client_.stream().binary(true);
    client_.stream().write(net::buffer(std::string{"abc"}));

    beast::error_code ec;
    beast::flat_buffer buffer;
    client_.stream().read(buffer, ec);
    EXPECT_EQ(ec, websocket::error::closed);
    EXPECT_EQ(client_.stream().reason().code, websocket::close_code::unknown_data);
    EXPECT_FALSE(handler_called);
    EXPECT_TRUE(wait_for_session_end());
}

// guards against: an empty message being sent for messages that need no reply (notifications)
// expected: nothing is sent when the handler never calls its reply sender
// how: send a message the handler ignores, then one it answers; the first thing read must be
// the second reply
TEST_F(SessionTest, SendsNothingWhenHandlerDoesNotReply)
{
    start([](std::string_view message, const ReplySender& reply) {
        if (message != "ignored") {
            reply(std::string{message});
        }
    });

    client_.send("ignored");
    client_.send("answered");
    EXPECT_EQ(client_.read(), "answered");
}

// guards against: an off-by-one in the size limit rejecting valid messages
// expected: a message of exactly kMaxMessageBytes is accepted
// how: send exactly the limit and check the handler saw the whole message
TEST_F(SessionTest, AcceptsMessageAtSizeLimit)
{
    start([](std::string_view message, const ReplySender& reply) { reply(std::to_string(message.size())); });
    client_.send(std::string(sentiment::ipc::kMaxMessageBytes, 'x'));
    EXPECT_EQ(client_.read(), std::to_string(sentiment::ipc::kMaxMessageBytes));
}

// guards against: a client exhausting engine memory with one huge message
// expected: one byte over the limit closes the connection with "too big" and frees the session
// how: send kMaxMessageBytes + 1, read the close reason, wait for the session to be destroyed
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

// guards against: sessions leaking when the client app crashes instead of closing
// expected: an abrupt disconnect (no close frame) still ends and frees the session
// how: close the raw TCP socket under the websocket, then wait for the session to be destroyed
TEST_F(SessionTest, EndsWhenClientDropsWithoutClosing)
{
    start(echo);
    client_.stream().next_layer().close();
    EXPECT_TRUE(wait_for_session_end());
}

// guards against: replies being lost on shutdown (a close frame sent ahead of queued messages)
// expected: messages queued before close() arrive first, then the close with "going away"
// how: queue two messages and close in one go, then read everything the client receives
TEST_F(SessionTest, CloseSendsQueuedMessagesFirst)
{
    start_serving();
    {
        const auto session = session_.lock();
        session->send("first");
        session->send("second");
        session->close();
    }
    EXPECT_EQ(client_.read(), "first");
    EXPECT_EQ(client_.read(), "second");

    beast::error_code ec;
    beast::flat_buffer buffer;
    client_.stream().read(buffer, ec);
    EXPECT_EQ(ec, websocket::error::closed);
    EXPECT_EQ(client_.stream().reason().code, websocket::close_code::going_away);
    EXPECT_TRUE(wait_for_session_end());
}

TEST_F(SessionTest, DropsMessagesSentAfterClose)
{
    start_serving();
    {
        const auto session = session_.lock();
        session->close();
        session->send("late");
    }
    beast::error_code ec;
    beast::flat_buffer buffer;
    client_.stream().read(buffer, ec);
    EXPECT_EQ(ec, websocket::error::closed);
    EXPECT_EQ(buffer.size(), 0u);
}

// guards against: a session stuck forever when it is closed before its handshake finished
// expected: closing during the handshake ends the session
// how: connect without sending a handshake, close the session, wait for it to be freed
TEST_F(SessionTest, CloseDuringHandshakeEndsSession)
{
    serve(echo);
    session_.lock()->close();
    EXPECT_TRUE(wait_for_session_end());
}

TEST_F(SessionTest, AbortEndsSession)
{
    start(echo);
    session_.lock()->abort();
    EXPECT_TRUE(wait_for_session_end());
}

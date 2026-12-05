// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/engine_client.hpp"
#include "ipc/json_rpc.hpp"
#include "ipc/server.hpp"
#include "test_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace json = boost::json;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using sentiment::ipc::CommandError;
using sentiment::ipc::DiscoveryInfo;
using sentiment::ipc::EngineClient;

namespace {

constexpr auto kTimeout = std::chrono::seconds{5};

// serves one client with test commands, through a real Session so events can be pushed
class EngineClientTest : public ::testing::Test {
protected:
    // registers the test commands and accepts one client on a background thread
    void SetUp() override
    {
        dispatcher_.add("test.echo", [](const json::value& params) { return params; });
        dispatcher_.add("test.event_first", [this](const json::value&) -> json::value {
            // queued before the reply, so the client receives the event first
            session_.lock()->send(R"({"jsonrpc": "2.0", "method": "test.happened"})");
            return "after event";
        });

        acceptor_.async_accept([this](boost::beast::error_code ec, tcp::socket socket) {
            if (ec) {
                return;
            }
            auto session = std::make_shared<sentiment::ipc::Session>(
                std::move(socket), std::string{sentiment::test::kTestToken},
                [this](std::string_view message, sentiment::ipc::ReplySender reply) {
                    // stands in for an engine that hangs mid-command
                    if (message.find("test.never_replies") != std::string_view::npos) {
                        return;
                    }
                    dispatcher_.handle(message, std::move(reply));
                });
            session_ = session;
            session->run();
        });
        server_thread_ = std::jthread{[this] { server_ioc_.run(); }};
    }

    // stops the server loop so the server thread can be joined
    void TearDown() override
    {
        server_ioc_.stop();
    }

    // discovery info pointing at the test server
    DiscoveryInfo info(std::string_view token = sentiment::test::kTestToken)
    {
        return DiscoveryInfo{.port = acceptor_.local_endpoint().port(), .token = std::string{token}};
    }

    net::io_context server_ioc_;
    tcp::acceptor acceptor_{server_ioc_, {net::ip::make_address("127.0.0.1"), 0}, /*reuse_addr=*/false};
    sentiment::ipc::JsonRpcDispatcher dispatcher_;
    std::weak_ptr<sentiment::ipc::Session> session_;
    std::jthread server_thread_;
};

} // namespace

TEST_F(EngineClientTest, CallReturnsResult)
{
    EngineClient client{info(), kTimeout};
    EXPECT_EQ(client.call("test.echo", json::object{{"a", 1}}), json::parse(R"({"a": 1})"));
}

TEST_F(EngineClientTest, CallLeavesOutNullParams)
{
    EngineClient client{info(), kTimeout};
    EXPECT_TRUE(client.call("test.echo").is_null());
}

TEST_F(EngineClientTest, ConsecutiveCallsGetTheirOwnResults)
{
    EngineClient client{info(), kTimeout};
    EXPECT_EQ(client.call("test.echo", json::array{1}), json::array{1});
    EXPECT_EQ(client.call("test.echo", json::array{2}), json::array{2});
}

// guards against: an event that arrives before the reply being returned as the command's result
// expected: call() skips messages without the request's id and returns the real result
// how: a command that pushes an event before replying
TEST_F(EngineClientTest, CallSkipsEventsBeforeReply)
{
    EngineClient client{info(), kTimeout};
    EXPECT_EQ(client.call("test.event_first"), "after event");
}

TEST_F(EngineClientTest, CallThrowsCommandErrorForErrorReply)
{
    EngineClient client{info(), kTimeout};
    try {
        client.call("test.missing");
        ADD_FAILURE() << "expected CommandError";
    } catch (const CommandError& e) {
        EXPECT_EQ(e.code(), sentiment::ipc::kMethodNotFound);
    }
}

// guards against: sentiment-ctl hanging forever on a frozen engine, exactly when it's needed most
// expected: a call with no reply gives up after the timeout and throws
// how: send a command the server never answers, with a short timeout
TEST_F(EngineClientTest, CallTimesOutWhenEngineNeverReplies)
{
    EngineClient client{info(), std::chrono::milliseconds{200}};
    const auto start = std::chrono::steady_clock::now();
    EXPECT_THROW(client.call("test.never_replies"), boost::system::system_error);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds{5});
}

// guards against: a deadline left over from connecting failing every later call on an idle client
// expected: each call gets a fresh timeout, however long the client sat idle
// how: wait longer than the timeout after connecting, then call
TEST_F(EngineClientTest, CallSucceedsAfterIdlePeriod)
{
    EngineClient client{info(), std::chrono::milliseconds{200}};
    std::this_thread::sleep_for(std::chrono::milliseconds{400});
    EXPECT_EQ(client.call("test.echo", json::array{1}), json::array{1});
}

TEST_F(EngineClientTest, ConnectRejectsWrongToken)
{
    EXPECT_THROW(EngineClient(info("wrong-token"), kTimeout), boost::system::system_error);
}

// these messages are shown to users, and boost's own carry source paths and function names
TEST_F(EngineClientTest, ErrorsSayOnlyTheStepAndTheReason)
{
    try {
        EngineClient client{info("wrong-token"), kTimeout};
        FAIL() << "connected with a wrong token";
    } catch (const boost::system::system_error& error) {
        const std::string text = error.what();
        EXPECT_EQ(text.rfind("engine refused the connection (HTTP 401): ", 0), 0u) << text;
        EXPECT_EQ(text.find('['), std::string::npos) << text;
        EXPECT_EQ(text.find(" at "), std::string::npos) << text;
    }
}

TEST(EngineClient, ConnectFailsWhenNothingListens)
{
    // bind a free port, then release it so nothing listens there
    net::io_context ioc;
    unsigned short port = 0;
    {
        tcp::acceptor acceptor{ioc, {net::ip::make_address("127.0.0.1"), 0}};
        port = acceptor.local_endpoint().port();
    }
    EXPECT_THROW(EngineClient(DiscoveryInfo{.port = port, .token = "token"}, kTimeout),
                 boost::system::system_error);
}

// guards against: events pushed by the engine never reaching a client that is only listening, or
// a wait that ends without one breaking the connection so the next event is lost
// expected: next_event returns the pushed events in order; a wait with nothing pushed returns
// nothing and a later wait still receives the event
// how: wait on a quiet connection, then push two events and read them
TEST_F(EngineClientTest, NextEventReturnsPushedEventsAndSurvivesAnEmptyWait)
{
    EngineClient client{info(), kTimeout};
    client.call("test.echo", json::object{{"a", 1}});

    EXPECT_FALSE(client.next_event(std::chrono::milliseconds{100}));
    EXPECT_FALSE(client.next_event(std::chrono::milliseconds{50}));

    session_.lock()->send(R"({"jsonrpc": "2.0", "method": "test.first", "params": {"n": 1}})");
    session_.lock()->send(R"({"jsonrpc": "2.0", "method": "test.second"})");
    const auto first = client.next_event(kTimeout);
    ASSERT_TRUE(first);
    EXPECT_EQ(first->at("method"), "test.first");
    EXPECT_EQ(first->at("params"), json::parse(R"({"n": 1})"));
    const auto second = client.next_event(kTimeout);
    ASSERT_TRUE(second);
    EXPECT_EQ(second->at("method"), "test.second");
}

// guards against: an engine that shuts down looking like a quiet one, so a listening client waits
// forever on a dead connection instead of reconnecting
// expected: next_event throws a system_error once the engine closes the connection
// how: close the session from the server side, then wait for an event
TEST_F(EngineClientTest, NextEventThrowsWhenTheEngineClosesTheConnection)
{
    EngineClient client{info(), kTimeout};
    session_.lock()->close();
    EXPECT_THROW(client.next_event(kTimeout), boost::system::system_error);
}

TEST_F(EngineClientTest, CallAfterNextEventIsRefused)
{
    EngineClient client{info(), kTimeout};
    EXPECT_FALSE(client.next_event(std::chrono::milliseconds{20}));
    EXPECT_THROW(client.call("test.echo"), std::logic_error);
}

TEST_F(EngineClientTest, NextEventSkipsRepliesNobodyIsWaitingFor)
{
    EngineClient client{info(), kTimeout};
    // a reply shows the session is open; one pushed before that would be dropped
    client.call("test.echo");
    session_.lock()->send(R"({"jsonrpc": "2.0", "id": 99, "result": "late"})");
    session_.lock()->send(R"({"jsonrpc": "2.0", "method": "test.after"})");
    const auto event = client.next_event(kTimeout);
    ASSERT_TRUE(event);
    EXPECT_EQ(event->at("method"), "test.after");
}

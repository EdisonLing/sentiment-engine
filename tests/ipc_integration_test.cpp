// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_engine.hpp"
#include "ipc/discovery.hpp"
#include "ipc/event_publisher.hpp"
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
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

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
        engine_.set_listener(&publisher_);
        server_thread_ = std::jthread{[this] { server_ioc_.run(); }};
    }

    // stops the server loop so the server thread can be joined
    void TearDown() override
    {
        server_ioc_.stop();
    }

    // shuts the listener down the way the engine does
    sentiment::test::FakeEngine engine_;
    // sends the engine's events to every client, like the engine does
    sentiment::ipc::EventPublisher publisher_{
        [this](std::string message) { listener_->broadcast(std::move(message)); }};
    sentiment::ipc::Translator translator_{engine_, [this] {
        listener_->stop(std::chrono::seconds{5}, [] {});
    }, {}, {}, &publisher_};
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

// guards against: a client that asks for a shutdown while a clip is being saved never hearing
// where the clip went
// expected: the reply, then clip.saved, and only then the close
// how: announce a save, ask for the shutdown, let the save end in the status before its event (as
// the engine does while it reads the clip's length), and read everything that comes
TEST_F(IpcIntegrationTest, ShutdownWaitsForTheClipAndItsEvent)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(kPingRequest);
    client.read();

    engine_.saving_clip = true;
    engine_.listener->on_clip_save_started();
    EXPECT_EQ(json::parse(client.read()).at("method"), "clip.saving");
    client.send(R"({"jsonrpc": "2.0", "id": 9, "method": "engine.shutdown"})");
    EXPECT_EQ(json::parse(client.read()).at("id"), 9);
    engine_.saving_clip = false;
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    engine_.listener->on_clip_saved({"C:\\Videos\\clip.mp4", std::chrono::milliseconds{1500}});

    EXPECT_EQ(json::parse(client.read()).at("method"), "clip.saved");
    boost::beast::error_code ec;
    boost::beast::flat_buffer buffer;
    client.stream().read(buffer, ec);
    EXPECT_EQ(ec, boost::beast::websocket::error::closed);
}

// guards against: an engine event never reaching a connected client, or reaching only the client
// that asked
// expected: every connected client reads the notification
// how: connect two clients, report a clip from the engine's side, read from both
TEST_F(IpcIntegrationTest, EngineEventsReachEveryClient)
{
    sentiment::test::TestClient first;
    sentiment::test::TestClient second;
    first.open(listener_->port());
    second.open(listener_->port());
    // a reply proves the server has finished with the client's handshake
    first.send(kPingRequest);
    second.send(kPingRequest);
    first.read();
    second.read();

    engine_.listener->on_clip_saved({"C:\\Videos\\clip.mp4", std::chrono::milliseconds{1500}});

    const json::value expected = json::parse(R"({"jsonrpc": "2.0", "method": "clip.saved",
        "params": {"path": "C:\\Videos\\clip.mp4", "duration_ms": 1500}})");
    EXPECT_EQ(json::parse(first.read()), expected);
    EXPECT_EQ(json::parse(second.read()), expected);
}

// guards against: an event overtaking the reply of the command that caused it, so a client sees a
// recording stop before it knows the recording started
// expected: the reply is always read before the event, however the two threads interleave
// how: the fake engine reports the recording started and stopped from another thread while
// recording.start is being handled, many times over, and each time the reply must be read first
TEST_F(IpcIntegrationTest, AnEventNeverOvertakesTheReplyOfTheCommandThatCausedIt)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(kPingRequest);
    client.read();

    engine_.during_call = [this] {
        std::jthread thread{[this] {
            engine_.listener->on_recording_started({"C:\\Videos\\r.mp4", std::chrono::milliseconds{0}});
            engine_.listener->on_recording_stopped({"C:\\Videos\\r.mp4", std::chrono::milliseconds{0}},
                                                   sentiment::core::StopReason::encoder_failed);
        }};
    };
    for (int i = 1; i <= 100; ++i) {
        client.send(R"({"jsonrpc": "2.0", "id": )" + std::to_string(i) + R"(, "method": "recording.start"})");
        const json::value reply = json::parse(client.read());
        ASSERT_TRUE(reply.as_object().contains("id")) << "the event came before the reply: " << reply;
        EXPECT_EQ(reply.at("id"), i);
        EXPECT_EQ(json::parse(client.read()).at("method"), "recording.started");
        EXPECT_EQ(json::parse(client.read()).at("method"), "recording.stopped");
    }
}

// guards against: one client's slow start leaving every other client without answers
// expected: a second client's status request is answered while the first one's recording starts
// how: hold the fake engine inside the start until the second client has read its status
TEST_F(IpcIntegrationTest, AStartingRecordingDoesNotHoldUpOtherClients)
{
    sentiment::test::TestClient first;
    sentiment::test::TestClient second;
    first.open(listener_->port());
    second.open(listener_->port());

    std::promise<void> entered;
    std::promise<void> finish;
    engine_.during_call = [&entered, done = finish.get_future().share()] {
        entered.set_value();
        // bounded, so a start that blocks the server fails the test instead of hanging it
        done.wait_for(std::chrono::seconds{2});
    };
    first.send(R"({"jsonrpc": "2.0", "id": 5, "method": "recording.start"})");
    ASSERT_EQ(entered.get_future().wait_for(std::chrono::seconds{5}), std::future_status::ready);

    const auto asked = std::chrono::steady_clock::now();
    second.send(R"({"jsonrpc": "2.0", "id": 6, "method": "engine.status"})");
    EXPECT_EQ(json::parse(second.read()).at("id"), 6);
    EXPECT_LT(std::chrono::steady_clock::now() - asked, std::chrono::seconds{1});

    finish.set_value();
    EXPECT_EQ(json::parse(first.read()).at("id"), 5);
}

// guards against: a command that answers only the client that sent it, with the engine's call
// never happening over the real server
// expected: buffer.save over the websocket makes the engine call and the client reads a null result
// how: send it through the real server and listener
TEST_F(IpcIntegrationTest, EngineCommandsWorkOverWebsocket)
{
    sentiment::test::TestClient client;
    client.open(listener_->port());
    client.send(R"({"jsonrpc": "2.0", "id": 4, "method": "buffer.save"})");
    EXPECT_EQ(json::parse(client.read()), json::parse(R"({"jsonrpc": "2.0", "id": 4, "result": null})"));
    EXPECT_EQ(engine_.calls, std::vector<std::string>{"save_clip"});
}

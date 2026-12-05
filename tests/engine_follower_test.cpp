// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_engine.hpp"
#include "ipc/discovery.hpp"
#include "ipc/engine_follower.hpp"
#include "ipc/event_publisher.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "temp_directory.hpp"
#include "test_client.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace json = boost::json;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

using namespace std::chrono_literals;
using sentiment::ipc::EngineFollower;
using sentiment::ipc::FollowerCallbacks;

// a running engine as the follower sees it: the real listener, translator and publisher over a
// fake engine, with its discovery file
class RunningEngine {
public:
    // starts serving and writes the discovery file
    explicit RunningEngine(const std::filesystem::path& discovery_path)
    {
        listener_ = std::make_shared<sentiment::ipc::Listener>(
            ioc_, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0}, std::string{sentiment::test::kTestToken},
            [this](std::string_view message, sentiment::ipc::ReplySender reply) {
                translator_.handle(message, std::move(reply));
            });
        listener_->run();
        discovery_ = std::make_unique<sentiment::ipc::DiscoveryFile>(
            discovery_path,
            sentiment::ipc::DiscoveryInfo{.port = listener_->port(), .token = std::string{sentiment::test::kTestToken},
                                          .pid = 1, .protocol = 1});
        thread_ = std::jthread{[this] { ioc_.run(); }};
    }

    // drops every connection, like an engine that is gone
    ~RunningEngine()
    {
        listener_->stop(0ms, [] {});
        std::this_thread::sleep_for(100ms);
        ioc_.stop();
    }

    sentiment::test::FakeEngine engine;
    // reports events the way the engine does
    sentiment::ipc::EventPublisher publisher{
        [this](std::string message) { listener_->broadcast(std::move(message)); }};

private:
    sentiment::ipc::Translator translator_{engine, [] {}};
    net::io_context ioc_;
    std::shared_ptr<sentiment::ipc::Listener> listener_;
    std::unique_ptr<sentiment::ipc::DiscoveryFile> discovery_;
    std::jthread thread_;
};

// what the follower reported, kept for the test to wait on
class Reports {
public:
    // callbacks that record into this
    FollowerCallbacks callbacks()
    {
        return {
            .connected = [this](json::value status) { add("connected " + std::string{status.at("buffer").as_string()}); },
            .event = [this](json::value event) { add("event " + std::string{event.at("method").as_string()}); },
            .disconnected = [this] { add("disconnected"); },
            .problem = [this](std::string message) { add("problem " + message); },
        };
    }

    // waits up to 10 s until there are at least count reports, and returns them all
    std::vector<std::string> wait_for(std::size_t count) const
    {
        const auto give_up = std::chrono::steady_clock::now() + 10s;
        for (;;) {
            {
                const std::lock_guard lock{mutex_};
                if (reports_.size() >= count || std::chrono::steady_clock::now() >= give_up) {
                    return reports_;
                }
            }
            std::this_thread::sleep_for(10ms);
        }
    }

private:
    // keeps one report
    void add(std::string report)
    {
        const std::lock_guard lock{mutex_};
        reports_.push_back(std::move(report));
    }

    mutable std::mutex mutex_;
    std::vector<std::string> reports_;
};

} // namespace

// guards against: the overlay never learning the engine's state or missing its events
// expected: the follower reports the status on connecting, then each event in order
// how: run a fake engine with an armed buffer, then push two events
TEST(EngineFollowerTest, ReportsTheStatusThenEveryEvent)
{
    const sentiment::test::TempDirectory directory;
    const auto discovery = directory.path() / "engine.json";
    RunningEngine engine{discovery};
    engine.engine.engine_status.buffer = sentiment::core::OutputState::active;
    Reports reports;
    const EngineFollower follower{discovery, reports.callbacks(), 50ms};

    ASSERT_EQ(reports.wait_for(1), std::vector<std::string>{"connected active"});
    engine.publisher.on_clip_saved({"c.mp4", 1000ms});
    engine.publisher.on_buffer_armed();
    EXPECT_EQ(reports.wait_for(3),
              (std::vector<std::string>{"connected active", "event clip.saved", "event buffer.armed"}));
}

// guards against: the launcher and overlay sitting dark for a whole retry pause after the engine
// is ready, at startup and after a restart
// expected: an engine that appears just after following started, or just after one went away, is
// reached long before the retry pause is over
// how: a pause far longer than the test waits, with the engine started late, then replaced
TEST(EngineFollowerTest, ReachesAnEngineThatAppearsSoonWithoutWaitingTheRetryPause)
{
    const sentiment::test::TempDirectory directory;
    const auto discovery = directory.path() / "engine.json";
    Reports reports;
    const EngineFollower follower{discovery, reports.callbacks(), 60s};
    std::this_thread::sleep_for(300ms);

    std::optional<RunningEngine> engine{std::in_place, discovery};
    ASSERT_EQ(reports.wait_for(1).size(), 1u);
    engine.reset();
    ASSERT_EQ(reports.wait_for(2).size(), 2u);
    std::this_thread::sleep_for(300ms);
    engine.emplace(discovery);
    EXPECT_EQ(reports.wait_for(3).size(), 3u);
}

// guards against: an overlay that gives up when the engine isn't running yet, or stays on a dead
// connection after the engine restarts
// expected: it connects when the engine appears, reports the loss when it goes, and connects to the
// next one
// how: start the follower with no discovery file, then start, stop and start an engine
TEST(EngineFollowerTest, WaitsForTheEngineAndReconnectsAfterItRestarts)
{
    const sentiment::test::TempDirectory directory;
    const auto discovery = directory.path() / "engine.json";
    Reports reports;
    const EngineFollower follower{discovery, reports.callbacks(), 50ms};
    std::this_thread::sleep_for(200ms);
    EXPECT_TRUE(reports.wait_for(0).empty());

    {
        RunningEngine first{discovery};
        ASSERT_EQ(reports.wait_for(1), std::vector<std::string>{"connected stopped"});
    }
    ASSERT_EQ(reports.wait_for(2), (std::vector<std::string>{"connected stopped", "disconnected"}));

    RunningEngine second{discovery};
    EXPECT_EQ(reports.wait_for(3),
              (std::vector<std::string>{"connected stopped", "disconnected", "connected stopped"}));
}

// guards against: an overlay that shows nothing and says nothing when the running engine is too old
// to answer it
// expected: the refusal is reported once, not on every retry
// how: serve an engine that answers every request with "method not found" and wait through retries
TEST(EngineFollowerTest, SaysOnceThatTheEngineRefusedIt)
{
    const sentiment::test::TempDirectory directory;
    const auto discovery = directory.path() / "engine.json";
    net::io_context ioc;
    auto listener = std::make_shared<sentiment::ipc::Listener>(
        ioc, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0}, std::string{sentiment::test::kTestToken},
        [](std::string_view message, sentiment::ipc::ReplySender reply) {
            const json::value request = json::parse(message);
            reply(json::serialize(json::object{
                {"jsonrpc", "2.0"},
                {"id", request.at("id")},
                {"error", json::object{{"code", -32601}, {"message", "method not found"}}}}));
        });
    listener->run();
    const sentiment::ipc::DiscoveryFile file{
        discovery, sentiment::ipc::DiscoveryInfo{.port = listener->port(),
                                                 .token = std::string{sentiment::test::kTestToken},
                                                 .pid = 1,
                                                 .protocol = 1}};
    std::jthread server{[&ioc] { ioc.run(); }};

    Reports reports;
    {
        const EngineFollower follower{discovery, reports.callbacks(), 20ms};
        reports.wait_for(1);
        std::this_thread::sleep_for(300ms);
    }
    ioc.stop();

    const std::vector<std::string> seen = reports.wait_for(1);
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_NE(seen[0].find("method not found"), std::string::npos) << seen[0];
}

// guards against: closing the overlay hanging, whether or not an engine is there
// expected: the destructor returns quickly in both states and reports nothing further
// how: time the destruction of a connected follower and of one waiting to retry for a minute
TEST(EngineFollowerTest, StopsPromptlyWhetherConnectedOrWaiting)
{
    const sentiment::test::TempDirectory directory;
    const auto discovery = directory.path() / "engine.json";
    Reports reports;
    {
        const auto start = std::chrono::steady_clock::now();
        { const EngineFollower waiting{discovery, reports.callbacks(), 60s}; }
        EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
    }

    RunningEngine engine{discovery};
    auto connected = std::make_unique<EngineFollower>(discovery, reports.callbacks(), 50ms);
    ASSERT_EQ(reports.wait_for(1).size(), 1u);
    const auto start = std::chrono::steady_clock::now();
    connected.reset();
    EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
    EXPECT_EQ(reports.wait_for(1).size(), 1u);
}

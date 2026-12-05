// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/engine_follower.hpp"

#include "ipc/discovery.hpp"
#include "ipc/engine_client.hpp"
#include "ipc/json_rpc.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace sentiment::ipc {

namespace {

// how long each step of reaching the engine may take, which also bounds how long stopping can
constexpr std::chrono::seconds kStepTimeout{2};

// how often a quiet connection is checked for a stop request
constexpr std::chrono::milliseconds kStopCheckInterval{100};

} // namespace

// the thread starts last, once everything it reads exists
EngineFollower::EngineFollower(std::filesystem::path discovery_path, FollowerCallbacks callbacks,
                               std::chrono::milliseconds retry_delay)
    : discovery_path_{std::move(discovery_path)}
    , callbacks_{std::move(callbacks)}
    , retry_delay_{retry_delay}
    , thread_{[this] { run(); }}
{
}

// wakes a pause between attempts at once; a connection notices within the check interval
EngineFollower::~EngineFollower()
{
    {
        const std::lock_guard lock{mutex_};
        stop_ = true;
    }
    stop_requested_.notify_all();
    thread_.join();
}

// every failure (no discovery file, nothing listening, a broken connection) just means try again
void EngineFollower::run()
{
    auto quick_until = std::chrono::steady_clock::now() + kQuickRetryPeriod;
    while (!stopping()) {
        bool connected = false;
        try {
            follow_one_engine(connected);
        } catch (const CommandError& error) {
            const std::string message = std::string{"the engine refused engine.status: "} + error.what() +
                                        " (is it an older build?)";
            if (callbacks_.problem && message != reported_problem_) {
                reported_problem_ = message;
                callbacks_.problem(message);
            }
        } catch (const std::exception&) {
            // expected while no engine is running, so it is not logged on every attempt
        }
        if (connected && !stopping()) {
            callbacks_.disconnected();
            // most likely a restart
            quick_until = std::chrono::steady_clock::now() + kQuickRetryPeriod;
        }
        const bool quick = std::chrono::steady_clock::now() < quick_until;
        std::unique_lock lock{mutex_};
        stop_requested_.wait_for(lock, quick ? std::min(retry_delay_, kQuickRetryDelay) : retry_delay_,
                                 [this] { return stop_; });
    }
}

// the status is read first so the picture starts right, then events keep it current
void EngineFollower::follow_one_engine(bool& connected)
{
    const DiscoveryInfo info = read_discovery_file(discovery_path_);
    EngineClient client{info, kStepTimeout};
    boost::json::value status = client.call("engine.status");
    connected = true;
    reported_problem_.clear();
    callbacks_.connected(std::move(status));

    while (!stopping()) {
        if (auto event = client.next_event(kStopCheckInterval)) {
            callbacks_.event(std::move(*event));
        }
    }
}

// read under the lock the destructor sets it with
bool EngineFollower::stopping() const
{
    const std::lock_guard lock{mutex_};
    return stop_;
}

} // namespace sentiment::ipc

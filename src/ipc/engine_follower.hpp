// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/json/value.hpp>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace sentiment::ipc {

// what the follower reports. each is called from its thread, one at a time, and must not throw
struct FollowerCallbacks {
    // reached an engine; status is the result of engine.status
    std::function<void(boost::json::value status)> connected;
    // a notification the engine pushed
    std::function<void(boost::json::value notification)> event;
    // the engine that was reached is gone
    std::function<void()> disconnected;
    // an engine answered but refused what the follower asked, e.g. an older build; called once
    // until an engine is reached. may be left empty
    std::function<void(std::string message)> problem;
};

// the pause between attempts just after following starts or an engine goes away, when one is
// likely about to be there, and how long that lasts
inline constexpr std::chrono::milliseconds kQuickRetryDelay{100};
inline constexpr std::chrono::seconds kQuickRetryPeriod{5};

// stays connected to whichever engine is running, on its own thread: it reads the discovery file,
// connects, asks for the status and passes on every event, and when the engine goes away (or isn't
// there yet) it tries again until it is destroyed
class EngineFollower {
public:
    // starts following the engine that writes discovery_path; retry_delay is the pause between
    // attempts to reach it once the quick ones haven't
    EngineFollower(std::filesystem::path discovery_path, FollowerCallbacks callbacks,
                   std::chrono::milliseconds retry_delay = std::chrono::seconds{1});

    // stops following and waits for the thread, which takes at most a few seconds; no callback
    // runs after this returns
    ~EngineFollower();

    EngineFollower(const EngineFollower&) = delete;
    EngineFollower& operator=(const EngineFollower&) = delete;

private:
    // the thread: one connection after another until asked to stop
    void run();

    // follows one engine until it goes away or the follower is stopped; throws if it can't be
    // reached or the connection breaks
    void follow_one_engine(bool& connected);

    // whether the destructor asked the thread to end
    bool stopping() const;

    std::filesystem::path discovery_path_;
    FollowerCallbacks callbacks_;
    std::chrono::milliseconds retry_delay_;
    mutable std::mutex mutex_;
    std::condition_variable stop_requested_;
    // the problem last reported, so retrying doesn't repeat it; only the thread touches it
    std::string reported_problem_;
    bool stop_ = false;
    std::thread thread_;
};

} // namespace sentiment::ipc

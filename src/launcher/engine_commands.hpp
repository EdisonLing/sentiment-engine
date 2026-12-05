// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/json/value.hpp>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace sentiment::launcher {

// sends one command to the engine described by the discovery file and returns its result; throws a
// std::exception if there is no engine, it can't be reached or it refuses
boost::json::value send_engine_command(const std::filesystem::path& discovery_path, const std::string& method,
                                       const boost::json::value& params = nullptr);

// asks the engine to shut down; true if it accepted. an engine that answers busy (it is recording)
// is asked to stop the recording, and false is returned so the shutdown is asked again once that
// has finished. throws like send_engine_command
bool request_engine_shutdown(const std::filesystem::path& discovery_path);

// the pid of the engine the discovery file describes, or nullopt if there is no usable file
std::optional<std::uint32_t> discovered_engine_pid(const std::filesystem::path& discovery_path);

// sends commands from its own thread, in order, so a slow one (starting a recording waits for the
// encoders) never freezes the menu. a failure is described to report, from that thread, and so is
// a choice the engine says it couldn't save
class CommandSender {
public:
    CommandSender(std::filesystem::path discovery_path, std::function<void(const std::string&)> report);

    // finishes the command being sent, drops the ones still waiting and ends the thread
    ~CommandSender();

    CommandSender(const CommandSender&) = delete;
    CommandSender& operator=(const CommandSender&) = delete;

    // queues a command and returns at once
    void send(std::string method, boost::json::value params = nullptr);

private:
    // the thread: sends what is queued until asked to end
    void run();

    std::filesystem::path discovery_path_;
    std::function<void(const std::string&)> report_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::pair<std::string, boost::json::value>> queue_;
    bool stopping_ = false;
    std::thread thread_;
};

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/engine_commands.hpp"

#include "ipc/discovery.hpp"
#include "ipc/engine_client.hpp"
#include "ipc/json_rpc.hpp"
#include "ipc/translator.hpp"

#include <boost/json.hpp>

#include <chrono>
#include <exception>
#include <tuple>
#include <utility>

namespace sentiment::launcher {

namespace {

// long enough for encoders to start
constexpr std::chrono::seconds kCommandTimeout{15};

} // namespace

// a connection of its own for each command, so nothing is held open between them
boost::json::value send_engine_command(const std::filesystem::path& discovery_path, const std::string& method,
                                       const boost::json::value& params)
{
    ipc::EngineClient client{ipc::read_discovery_file(discovery_path), kCommandTimeout};
    return client.call(method, params);
}

// stopping the recording first keeps its file whole
bool request_engine_shutdown(const std::filesystem::path& discovery_path)
{
    try {
        send_engine_command(discovery_path, "engine.shutdown");
        return true;
    } catch (const ipc::CommandError& error) {
        if (error.code() != ipc::kEngineBusy) {
            throw;
        }
        send_engine_command(discovery_path, "recording.stop");
        return false;
    }
}

// a missing or half-written file means no engine is known
std::optional<std::uint32_t> discovered_engine_pid(const std::filesystem::path& discovery_path)
{
    try {
        return ipc::read_discovery_file(discovery_path).pid;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// the thread starts last, once everything it reads exists
CommandSender::CommandSender(std::filesystem::path discovery_path, std::function<void(const std::string&)> report)
    : discovery_path_{std::move(discovery_path)}
    , report_{std::move(report)}
    , thread_{[this] { run(); }}
{
}

// a command in flight is bounded by its timeout
CommandSender::~CommandSender()
{
    {
        const std::lock_guard lock{mutex_};
        stopping_ = true;
    }
    changed_.notify_all();
    thread_.join();
}

// hands the command to the thread
void CommandSender::send(std::string method, boost::json::value params)
{
    {
        const std::lock_guard lock{mutex_};
        queue_.emplace_back(std::move(method), std::move(params));
    }
    changed_.notify_all();
}

// the lock is not held while a command is in flight
void CommandSender::run()
{
    for (;;) {
        std::string method;
        boost::json::value params;
        {
            std::unique_lock lock{mutex_};
            changed_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) {
                return;
            }
            std::tie(method, params) = std::move(queue_.front());
            queue_.pop_front();
        }
        try {
            const boost::json::value result = send_engine_command(discovery_path_, method, params);
            // choosing a monitor or device succeeds even when the engine couldn't keep the choice
            const boost::json::object* fields = result.if_object();
            const boost::json::value* saved = fields != nullptr ? fields->if_contains("saved") : nullptr;
            if (saved != nullptr && saved->is_bool() && !saved->get_bool()) {
                const boost::json::value* problem = fields->if_contains("problem");
                report_("the choice wasn't saved: " +
                        (problem != nullptr && problem->is_string() ? std::string{problem->get_string()}
                                                                    : std::string{"unknown reason"}));
            }
        } catch (const std::exception& error) {
            report_(method + " failed: " + error.what());
        }
    }
}

} // namespace sentiment::launcher

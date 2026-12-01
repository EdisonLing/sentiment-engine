// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctl/control.hpp"

#include "ipc/discovery.hpp"
#include "ipc/engine_client.hpp"
#include "ipc/json_rpc.hpp"
#include "platform/process.hpp"

#include <boost/asio/error.hpp>
#include <boost/beast/websocket/error.hpp>
#include <boost/json.hpp>

#include <chrono>
#include <exception>
#include <filesystem>
#include <ostream>
#include <string_view>

namespace json = boost::json;
using sentiment::ipc::DiscoveryInfo;
using sentiment::ipc::EngineClient;

namespace sentiment::ctl {

namespace {

// how long to wait on each step of talking to the engine
constexpr std::chrono::seconds kTimeout{5};

// how long to wait for the engine to exit; longer than its 5 s grace period for closing clients
constexpr std::chrono::seconds kExitTimeout{10};

// prints how to use the tool
void print_usage(std::ostream& err)
{
    err << "usage: sentiment-ctl <command>\n"
        << "  ping  check that the engine is running and responding\n"
        << "  stop  shut the engine down gracefully and wait for it to exit\n";
}

// prints the engine's reply to engine.ping
int ping(const DiscoveryInfo& info, std::ostream& out)
{
    EngineClient client{info, kTimeout};
    out << json::serialize(client.call("engine.ping")) << "\n";
    return 0;
}

// asks the engine to shut down, then waits for its process to exit, which also unlocks its exe
int stop(const DiscoveryInfo& info, std::ostream& out, std::ostream& err)
{
    // opened before asking, so a pid reused by another process can't make us wait on that one
    const auto process = platform::ProcessHandle::open(info.pid);
    if (!process) {
        out << "not running (stale discovery file)\n";
        return 0;
    }

    {
        EngineClient client{info, kTimeout};
        client.call("engine.shutdown");
    }

    if (!process->wait_for_exit(kExitTimeout)) {
        err << "engine accepted the shutdown but did not exit (pid " << info.pid
            << "); end it in Task Manager\n";
        return 1;
    }
    out << "stopped\n";
    return 0;
}

} // namespace

// finds the engine through its discovery file, then runs the command; every failure becomes a
// message and an exit code instead of an exception
int run_command(std::string_view command, const std::filesystem::path& discovery_path,
                std::ostream& out, std::ostream& err)
{
    if (command != "ping" && command != "stop") {
        print_usage(err);
        return 2;
    }
    // stopping something that isn't running already has the result the caller wants
    const int not_running = command == "stop" ? 0 : 1;

    try {
        if (!std::filesystem::exists(discovery_path)) {
            out << "not running\n";
            return not_running;
        }
        const DiscoveryInfo info = ipc::read_discovery_file(discovery_path);

        try {
            return command == "ping" ? ping(info, out) : stop(info, out, err);
        } catch (const boost::system::system_error& e) {
            // a crashed engine leaves its file behind, but nothing listens on its port anymore
            if (e.code() == boost::asio::error::connection_refused) {
                out << "not running (stale discovery file)\n";
                return not_running;
            }
            // something answered but rejected the token: the file is stale and the port now
            // belongs to someone else, so its pid can't be trusted either
            if (e.code() == boost::beast::websocket::error::upgrade_declined) {
                err << "the engine's port rejected the discovery file's token; the file is "
                       "likely stale (" << e.what() << ")\n";
                return 1;
            }
            err << "engine not responding: " << e.what()
                << "\nif sentiment-engine.exe is frozen, end it in Task Manager\n";
            return 1;
        }
    } catch (const ipc::CommandError& e) {
        err << "engine refused: " << e.what() << " (code " << e.code() << ")\n";
        return 1;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return 1;
    }
}

} // namespace sentiment::ctl

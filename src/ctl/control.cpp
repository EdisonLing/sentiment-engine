// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctl/control.hpp"

#include "ipc/discovery.hpp"
#include "ipc/engine_client.hpp"
#include "ipc/json_rpc.hpp"
#include "platform/process.hpp"

#include <charconv>
#include <cstdint>
#include <boost/asio/error.hpp>
#include <boost/beast/websocket/error.hpp>
#include <boost/json.hpp>

#include <chrono>
#include <exception>
#include <filesystem>
#include <ostream>
#include <string>
#include <string_view>

namespace json = boost::json;
using sentiment::ipc::DiscoveryInfo;
using sentiment::ipc::EngineClient;

namespace sentiment::ctl {

namespace {

// how long to wait on each step of talking to the engine
constexpr std::chrono::seconds kTimeout{5};

// how long to wait for the engine to exit; longer than it takes to finish a clip (up to 10 s), close
// its clients (up to 5 s) and stop its outputs (up to 10 s)
constexpr std::chrono::seconds kExitTimeout{30};

// a command that is one engine call whose result is printed
struct EngineCall {
    std::string_view command;
    const char* method;
    const char* help;
};

constexpr EngineCall kEngineCalls[] = {
    {"status", "engine.status", "show what the replay buffer and the recording are doing"},
    {"arm", "buffer.arm", "start the replay buffer"},
    {"disarm", "buffer.disarm", "stop the replay buffer"},
    {"save", "buffer.save", "save the buffered footage as a clip (the file arrives as an event)"},
    {"apply-settings", "settings.apply", "use what changed in the settings file"},
    {"clips", "clip.list", "list the newest clips with their length and date"},
    {"start-recording", "recording.start", "start a recording and show its file"},
    {"stop-recording", "recording.stop", "stop the recording"},
};

// the call for a command, or nullptr if it isn't one of them
const EngineCall* find_engine_call(std::string_view command)
{
    for (const EngineCall& call : kEngineCalls) {
        if (call.command == command) {
            return &call;
        }
    }
    return nullptr;
}

// prints how to use the tool
void print_usage(std::ostream& err)
{
    err << "usage: sentiment-ctl <command>\n"
        << "  ping  check that the engine is running and responding\n"
        << "  stop  shut the engine down gracefully and wait for it to exit\n";
    err << "  watch [--count <n>] [--timeout <seconds>]\n"
        << "                   print the engine's events as they arrive\n";
    for (const EngineCall& call : kEngineCalls) {
        err << "  " << call.command << std::string(17 - call.command.size(), ' ') << call.help << "\n";
    }
}

// makes one engine call and prints its result, or "ok" when it has none
int engine_call(const DiscoveryInfo& info, const EngineCall& call, std::ostream& out)
{
    EngineClient client{info, kTimeout};
    const json::value result = client.call(call.method);
    out << (result.is_null() ? "ok" : json::serialize(result)) << "\n";
    return 0;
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
    const EngineCall* call = find_engine_call(command);
    if (command != "ping" && command != "stop" && call == nullptr) {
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
            if (call != nullptr) {
                return engine_call(info, *call, out);
            }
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

// from_chars takes no sign, spaces or trailing text, unlike stoul, which turns -1 into a huge number
int run_watch(const std::vector<std::string_view>& options, const std::filesystem::path& discovery_path,
              std::ostream& out, std::ostream& err)
{
    std::uint32_t count = 0;
    std::uint32_t timeout = 0;
    for (std::size_t i = 0; i < options.size(); i += 2) {
        std::uint32_t* target = options[i] == "--count" ? &count : options[i] == "--timeout" ? &timeout : nullptr;
        bool read = false;
        if (target != nullptr && i + 1 < options.size()) {
            const std::string_view text = options[i + 1];
            const char* end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, *target);
            read = result.ec == std::errc{} && result.ptr == end;
        }
        if (!read) {
            err << "usage: sentiment-ctl watch [--count <n>] [--timeout <seconds>]\n";
            return 2;
        }
    }
    return watch_events(discovery_path, count, std::chrono::seconds{timeout}, out, err);
}

// short waits, so the time limit is kept even while nothing happens
int watch_events(const std::filesystem::path& discovery_path, std::size_t count, std::chrono::seconds timeout,
                 std::ostream& out, std::ostream& err)
{
    try {
        // said the same way as by the other commands
        if (!std::filesystem::exists(discovery_path)) {
            out << "not running\n";
            return 1;
        }
        EngineClient client{ipc::read_discovery_file(discovery_path), kTimeout};
        const auto give_up = std::chrono::steady_clock::now() + timeout;
        std::size_t seen = 0;
        while (count == 0 || seen < count) {
            if (timeout.count() > 0 && std::chrono::steady_clock::now() >= give_up) {
                return count == 0 ? 0 : 1;
            }
            if (const auto event = client.next_event(std::chrono::milliseconds{100})) {
                // flushed, so a script reading the output sees each event as it happens
                out << json::serialize(*event) << std::endl;
                ++seen;
            }
        }
        return 0;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return 1;
    }
}

} // namespace sentiment::ctl

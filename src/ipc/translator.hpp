// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ipc/json_rpc.hpp"

#include <boost/json/value.hpp>

#include <functional>
#include <string>
#include <string_view>

namespace sentiment::ipc {

// version of the command protocol, published in the discovery file; bumped on any change that
// would break existing clients
inline constexpr int kProtocolVersion = 1;

// engine error codes start at 10000 (clear of JSON-RPC, HTTP and websocket close codes), one
// block of 1000 per method area; engine.* uses 10000-10999. see docs/protocol.md

// engine is doing work it won't drop (e.g. recording); reserved in the protocol now so clients
// handle it before any command returns it
inline constexpr int kEngineBusy = 10001;

// turns client messages into engine calls and replies
class Translator {
public:
    // registers every engine command with the dispatcher; request_shutdown starts a graceful
    // engine shutdown and must return without waiting for it
    explicit Translator(std::function<void()> request_shutdown);

    // handlers capture this, so copying would leave them pointing at the original
    Translator(const Translator&) = delete;
    Translator& operator=(const Translator&) = delete;

    // handles one client message; reply gets its answer, now or later, at most once, and never
    // for a notification
    void handle(std::string_view message, std::function<void(std::string)> reply) const;

private:
    // engine.ping: health check, answers without touching the engine
    boost::json::value handle_ping(const boost::json::value& params);

    // engine.shutdown: starts a graceful shutdown; the reply goes out before clients are closed
    boost::json::value handle_shutdown(const boost::json::value& params);

    std::function<void()> request_shutdown_;
    JsonRpcDispatcher dispatcher_;
};

} // namespace sentiment::ipc

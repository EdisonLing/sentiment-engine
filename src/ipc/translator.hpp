#pragma once

#include "ipc/json_rpc.hpp"

#include <boost/json/value.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace sentiment::ipc {

// version of the command protocol, published in the discovery file; bumped on any change that
// would break existing clients
inline constexpr int kProtocolVersion = 1;

// turns client messages into engine calls and replies
class Translator {
public:
    // registers every engine command with the dispatcher
    Translator();

    // handlers capture this, so copying would leave them pointing at the original
    Translator(const Translator&) = delete;
    Translator& operator=(const Translator&) = delete;

    // reply for one client message, or nullopt if it gets none (a notification)
    std::optional<std::string> handle(std::string_view message) const;

private:
    // engine.ping: health check, answers without touching the engine
    boost::json::value handle_ping(const boost::json::value& params);

    JsonRpcDispatcher dispatcher_;
};

} // namespace sentiment::ipc

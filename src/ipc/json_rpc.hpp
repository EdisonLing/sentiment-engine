#pragma once

#include <boost/json/value.hpp>

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace sentiment::ipc {

// standard JSON-RPC 2.0 error codes; the spec reserves -32768 to -32000, so engine-specific
// errors use codes outside that range
inline constexpr int kParseError = -32700;
inline constexpr int kInvalidRequest = -32600;
inline constexpr int kMethodNotFound = -32601;
inline constexpr int kInvalidParams = -32602;
inline constexpr int kInternalError = -32603;

// thrown by a command for an expected failure; becomes an error response with its code and message
class CommandError : public std::runtime_error {
public:
    // code and message are both sent to the client
    CommandError(int code, const std::string& message);

    // error code for the response
    int code() const;

private:
    int code_;
};

// runs one command: takes the request's params (null when absent) and returns its result
using CommandHandler = std::function<boost::json::value(const boost::json::value& params)>;

// parses JSON-RPC 2.0 messages, calls the registered command and builds the response; knows
// nothing about which commands exist
class JsonRpcDispatcher {
public:
    // registers a command under method; throws std::logic_error if method is already registered
    void add(std::string method, CommandHandler handler);

    // reply to one message, or nullopt for a notification (a valid request without an id)
    std::optional<std::string> handle(std::string_view message) const;

private:
    std::unordered_map<std::string, CommandHandler> commands_;
};

} // namespace sentiment::ipc

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/json/value.hpp>

#include <functional>
#include <memory>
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

// reply handle for one request: result or error sends the reply, from any thread. copies share
// one reply, so a command can hand it to another thread; the first reply wins and later ones are
// ignored. if the last copy is destroyed unanswered, an internal error is sent, so every request
// gets exactly one reply. for a notification nothing is ever sent
class Responder {
public:
    // answers the request with this id through send; method is only for the log
    Responder(boost::json::value id, bool is_notification, std::string method,
              std::function<void(std::string)> send);

    // replies with the command's result
    void result(boost::json::value value) const;

    // replies with an error; code and message are both sent to the client
    void error(int code, std::string_view message) const;

    // runs work and replies with what it returns, or with an error for what it throws: a
    // CommandError as it is, anything else as an internal error whose details go to the log
    void answer(const std::function<boost::json::value()>& work) const;

private:
    struct State;

    // sends response unless a reply was already given
    void reply(const std::string& response) const;

    std::shared_ptr<State> state_;
};

// runs one command: takes the request's params (null when absent) and returns its result
using CommandHandler = std::function<boost::json::value(const boost::json::value& params)>;

// runs one command that may answer after returning (e.g. after slow work on another thread)
// through responder; throwing before replying counts as the reply, like for CommandHandler
using AsyncCommandHandler =
    std::function<void(const boost::json::value& params, Responder responder)>;

// parses JSON-RPC 2.0 messages, calls the registered command and builds the response; knows
// nothing about which commands exist
class JsonRpcDispatcher {
public:
    // registers a command that returns its result; throws std::logic_error if method is already
    // registered
    void add(std::string method, CommandHandler handler);

    // registers a command that replies through a Responder, possibly later; throws
    // std::logic_error if method is already registered
    void add_async(std::string method, AsyncCommandHandler handler);

    // handles one message; send gets its reply, now or later from another thread, at most once,
    // and never for a notification (a valid request without an id)
    void handle(std::string_view message, std::function<void(std::string)> send) const;

private:
    std::unordered_map<std::string, AsyncCommandHandler> commands_;
};

} // namespace sentiment::ipc

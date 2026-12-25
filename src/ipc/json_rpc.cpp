// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/json_rpc.hpp"

#include <boost/json.hpp>

#include <atomic>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace json = boost::json;

namespace sentiment::ipc {

namespace {

// response carrying a command's result
std::string success_response(const json::value& id, json::value result)
{
    return json::serialize(json::object{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", std::move(result)},
    });
}

// response carrying an error code and message
std::string error_response(const json::value& id, int code, std::string_view message)
{
    return json::serialize(json::object{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", json::object{{"code", code}, {"message", message}}},
    });
}

// ids may be strings, numbers or null; objects, arrays and booleans are not allowed
bool is_valid_id(const json::value& id)
{
    return id.is_string() || id.is_number() || id.is_null();
}

// true if the request has "jsonrpc": "2.0", a string method, and params that are absent or structured
bool is_valid_request(const json::object& request)
{
    const json::value* version = request.if_contains("jsonrpc");
    const json::value* method = request.if_contains("method");
    const json::value* params = request.if_contains("params");
    return version != nullptr && version->is_string() && version->get_string() == "2.0" &&
           method != nullptr && method->is_string() &&
           (params == nullptr || params->is_object() || params->is_array());
}

} // namespace

// stores the code next to the message
CommandError::CommandError(int code, const std::string& message)
    : std::runtime_error{message}
    , code_{code}
{
}

// error code for the response
int CommandError::code() const
{
    return code_;
}

// one request's reply, shared by every copy of its Responder
struct Responder::State {
    json::value id;
    bool is_notification;
    std::string method;
    std::function<void(std::string)> send;
    // set by the first reply; atomic because copies may reply from different threads
    std::atomic<bool> replied = false;

    // the last copy is gone unanswered: the command dropped its request, so the client gets an
    // internal error instead of waiting forever
    ~State()
    {
        if (replied.exchange(true) || is_notification) {
            return;
        }
        std::cerr << "command " << method << " finished without replying\n";
        try {
            send(error_response(id, kInternalError, "internal error"));
        } catch (const std::exception& e) {
            // a destructor must not throw; the client is likely gone anyway
            std::cerr << "command " << method << ": reply failed: " << e.what() << "\n";
        }
    }
};

// all copies share one state, so only the first reply is sent
Responder::Responder(json::value id, bool is_notification, std::string method,
                     std::function<void(std::string)> send)
    : state_{std::make_shared<State>(std::move(id), is_notification, std::move(method),
                                     std::move(send))}
{
}

// replies with the command's result
void Responder::result(json::value value) const
{
    if (state_->is_notification) {
        state_->replied = true;
        return;
    }
    reply(success_response(state_->id, std::move(value)));
}

// replies with an error
void Responder::error(int code, std::string_view message) const
{
    if (state_->is_notification) {
        state_->replied = true;
        return;
    }
    reply(error_response(state_->id, code, message));
}

// a thrown CommandError is an expected failure, so only the others are logged
void Responder::answer(const std::function<json::value()>& work) const
{
    try {
        result(work());
    } catch (const CommandError& e) {
        error(e.code(), e.what());
    } catch (const std::exception& e) {
        // details stay in the engine log; the client only learns that the command failed
        std::cerr << "command " << state_->method << " failed: " << e.what() << "\n";
        error(kInternalError, "internal error");
    }
}

// the exchange makes the check and the claim one step, so two threads can't both send
void Responder::reply(const std::string& response) const
{
    if (!state_->replied.exchange(true)) {
        state_->send(response);
    }
}

// wraps the command so both kinds share one reply path
void JsonRpcDispatcher::add(std::string method, CommandHandler handler)
{
    add_async(std::move(method),
              [handler = std::move(handler)](const json::value& params, Responder responder) {
                  responder.answer([&] { return handler(params); });
              });
}

// registers a command; a duplicate name is a programming error
void JsonRpcDispatcher::add_async(std::string method, AsyncCommandHandler handler)
{
    if (!commands_.emplace(method, std::move(handler)).second) {
        throw std::logic_error{"JsonRpcDispatcher: method already registered: " + method};
    }
}

// validates the message, runs the command, and hands it a Responder for the reply; the order of
// checks follows the spec
void JsonRpcDispatcher::handle(std::string_view message, std::function<void(std::string)> send) const
{
    boost::system::error_code ec;
    const json::value parsed = json::parse(message, ec);
    if (ec) {
        send(error_response(nullptr, kParseError, "parse error"));
        return;
    }
    if (parsed.is_array()) {
        send(error_response(nullptr, kInvalidRequest, "batch requests are not supported"));
        return;
    }
    const json::object* request = parsed.if_object();
    if (request == nullptr) {
        send(error_response(nullptr, kInvalidRequest, "invalid request"));
        return;
    }

    // an id that is present but invalid can't be echoed back, so the error goes to id null
    const json::value* id = request->if_contains("id");
    if (id != nullptr && !is_valid_id(*id)) {
        send(error_response(nullptr, kInvalidRequest, "invalid request"));
        return;
    }
    const json::value reply_id = id != nullptr ? *id : json::value{nullptr};

    // invalid requests always get a reply, even without an id
    if (!is_valid_request(*request)) {
        send(error_response(reply_id, kInvalidRequest, "invalid request"));
        return;
    }

    // a valid request with no id member is a notification: it runs, but never gets a reply,
    // not even an error; "id": null is a normal request
    const bool is_notification = id == nullptr;
    const json::string& method_name = request->at("method").get_string();
    std::string method{method_name.data(), method_name.size()};
    const json::value* params = request->if_contains("params");

    const Responder responder{reply_id, is_notification, method, std::move(send)};
    const auto command = commands_.find(method);
    if (command == commands_.end()) {
        responder.error(kMethodNotFound, "method not found");
        return;
    }
    try {
        command->second(params != nullptr ? *params : json::value{}, responder);
    } catch (...) {
        responder.answer([]() -> json::value { throw; });
    }
}

} // namespace sentiment::ipc

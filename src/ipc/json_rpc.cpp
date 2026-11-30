#include "ipc/json_rpc.hpp"

#include <boost/json.hpp>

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

// registers a command; a duplicate name is a programming error
void JsonRpcDispatcher::add(std::string method, CommandHandler handler)
{
    if (!commands_.emplace(method, std::move(handler)).second) {
        throw std::logic_error{"JsonRpcDispatcher: method already registered: " + method};
    }
}

// validates the message, runs the command, and builds the reply; the order of checks follows the spec
std::optional<std::string> JsonRpcDispatcher::handle(std::string_view message) const
{
    boost::system::error_code ec;
    const json::value parsed = json::parse(message, ec);
    if (ec) {
        return error_response(nullptr, kParseError, "parse error");
    }
    if (parsed.is_array()) {
        return error_response(nullptr, kInvalidRequest, "batch requests are not supported");
    }
    const json::object* request = parsed.if_object();
    if (request == nullptr) {
        return error_response(nullptr, kInvalidRequest, "invalid request");
    }

    // an id that is present but invalid can't be echoed back, so the error goes to id null
    const json::value* id = request->if_contains("id");
    if (id != nullptr && !is_valid_id(*id)) {
        return error_response(nullptr, kInvalidRequest, "invalid request");
    }
    const json::value reply_id = id != nullptr ? *id : json::value{nullptr};

    // invalid requests always get a reply, even without an id
    if (!is_valid_request(*request)) {
        return error_response(reply_id, kInvalidRequest, "invalid request");
    }

    // a valid request with no id member is a notification: it runs, but never gets a reply,
    // not even an error; "id": null is a normal request
    const bool is_notification = id == nullptr;
    const json::string& method = request->at("method").get_string();
    const json::value* params = request->if_contains("params");

    std::string reply;
    const auto command = commands_.find(std::string{method.data(), method.size()});
    if (command == commands_.end()) {
        reply = error_response(reply_id, kMethodNotFound, "method not found");
    } else {
        try {
            reply = success_response(reply_id,
                                     command->second(params != nullptr ? *params : json::value{}));
        } catch (const CommandError& e) {
            reply = error_response(reply_id, e.code(), e.what());
        } catch (const std::exception& e) {
            // details stay in the engine log; the client only learns that the command failed
            std::cerr << "command " << method.c_str() << " failed: " << e.what() << "\n";
            reply = error_response(reply_id, kInternalError, "internal error");
        }
    }

    if (is_notification) {
        return std::nullopt;
    }
    return reply;
}

} // namespace sentiment::ipc

// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/engine_client.hpp"

#include "ipc/json_rpc.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/http.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace beast = boost::beast;
namespace http = beast::http;
namespace json = boost::json;
namespace net = boost::asio;
namespace websocket = beast::websocket;
using tcp = net::ip::tcp;

namespace sentiment::ipc {

namespace {

// a system_error whose text is only the step and the reason. boost's own adds the source file and
// function it came from, which would end up in notifications and on the terminal
class ConnectionError : public boost::system::system_error {
public:
    // keeps the code for callers and builds the text once
    ConnectionError(beast::error_code ec, const std::string& step)
        : boost::system::system_error{ec}
        , text_{step + ": " + ec.message()}
    {
    }

    // the step and the reason
    const char* what() const noexcept override { return text_.c_str(); }

private:
    std::string text_;
};

// throws ec as a system_error naming the step that failed
void throw_if_failed(beast::error_code ec, const char* step)
{
    if (ec) {
        throw ConnectionError{ec, step};
    }
}

} // namespace

// async operations run to completion one at a time, so the tcp_stream deadline can bound each one
EngineClient::EngineClient(const DiscoveryInfo& info, std::chrono::steady_clock::duration timeout)
    : ws_{ioc_}
    , timeout_{timeout}
{
    beast::error_code ec;
    auto& stream = beast::get_lowest_layer(ws_);

    stream.expires_after(timeout_);
    stream.async_connect(tcp::endpoint{net::ip::make_address("127.0.0.1"), info.port},
                         [&ec](beast::error_code result) { ec = result; });
    run_pending();
    throw_if_failed(ec, "connect");

    ws_.set_option(websocket::stream_base::decorator(
        [token = info.token](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer " + token);
        }));
    websocket::response_type response;
    stream.expires_after(timeout_);
    ws_.async_handshake(response, "127.0.0.1", "/", [&ec](beast::error_code result) { ec = result; });
    run_pending();
    if (ec == websocket::error::upgrade_declined) {
        throw ConnectionError{
            ec, "engine refused the connection (HTTP " + std::to_string(response.result_int()) + ")"};
    }
    throw_if_failed(ec, "handshake");
}

// a polite close keeps the engine's log free of dropped-connection errors
EngineClient::~EngineClient()
{
    if (!ws_.is_open()) {
        return;
    }
    beast::get_lowest_layer(ws_).expires_after(timeout_);
    ws_.async_close(websocket::close_code::normal, [](beast::error_code) {});
    try {
        run_pending();
    } catch (...) {
        // a destructor must not throw; the socket closes either way
    }
}

// one request in flight at a time; replies are matched by id, so events in between are skipped
json::value EngineClient::call(std::string_view method, json::value params)
{
    if (event_read_open_) {
        throw std::logic_error{"EngineClient: call() after next_event()"};
    }
    const std::int64_t id = next_id_++;
    json::object request{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    if (!params.is_null()) {
        request["params"] = std::move(params);
    }
    const std::string text = json::serialize(request);

    // one deadline for the whole call, so a stream of events can't stretch it
    auto& stream = beast::get_lowest_layer(ws_);
    stream.expires_after(timeout_);

    beast::error_code ec;
    ws_.text(true);
    ws_.async_write(net::buffer(text), [&ec](beast::error_code result, std::size_t) { ec = result; });
    run_pending();
    throw_if_failed(ec, "send");

    for (;;) {
        beast::flat_buffer buffer;
        ws_.async_read(buffer, [&ec](beast::error_code result, std::size_t) { ec = result; });
        run_pending();
        throw_if_failed(ec, "receive");

        const json::value message = json::parse(beast::buffers_to_string(buffer.data()));
        const json::object& object = message.as_object();
        const json::value* reply_id = object.if_contains("id");
        if (reply_id == nullptr || *reply_id != id) {
            continue;
        }
        if (const json::value* error = object.if_contains("error")) {
            throw CommandError{json::value_to<int>(error->at("code")),
                               json::value_to<std::string>(error->at("message"))};
        }
        return object.at("result");
    }
}

// the read is started once and kept open across waits: run_for stops handling at the deadline but
// cancels nothing, and cancelling a websocket read would leave the stream unusable
std::optional<json::value> EngineClient::next_event(std::chrono::steady_clock::duration wait)
{
    const auto deadline = std::chrono::steady_clock::now() + wait;
    for (;;) {
        if (!event_read_open_) {
            beast::get_lowest_layer(ws_).expires_never();
            event_buffer_.clear();
            event_read_done_ = false;
            ws_.async_read(event_buffer_, [this](beast::error_code ec, std::size_t) {
                event_error_ = ec;
                event_read_done_ = true;
            });
            event_read_open_ = true;
        }

        ioc_.restart();
        ioc_.run_for(std::max(deadline - std::chrono::steady_clock::now(), std::chrono::steady_clock::duration::zero()));
        if (!event_read_done_) {
            return std::nullopt;
        }
        event_read_open_ = false;
        throw_if_failed(event_error_, "receive");

        json::value message = json::parse(beast::buffers_to_string(event_buffer_.data()));
        const json::object& object = message.as_object();
        if (object.if_contains("id") == nullptr && object.if_contains("method") != nullptr) {
            return message;
        }
        // a reply nobody waits for: look at the next message, within the same wait
    }
}

// restart() is needed because run() leaves the context stopped once it runs out of work
void EngineClient::run_pending()
{
    ioc_.restart();
    ioc_.run();
}

} // namespace sentiment::ipc

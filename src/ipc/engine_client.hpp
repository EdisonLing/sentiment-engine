// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ipc/discovery.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/json/value.hpp>

#include <chrono>
#include <cstdint>
#include <string_view>

namespace sentiment::ipc {

// blocking JSON-RPC client for this repo's dev tools and tests (sentiment-ctl). it is GPL like
// the rest of the engine, so the proprietary app never links it and uses its own websocket client
class EngineClient {
public:
    // connects to the engine described by info and authenticates; every later step also gives
    // up after timeout; throws boost::system::system_error on failure or timeout
    EngineClient(const DiscoveryInfo& info, std::chrono::steady_clock::duration timeout);

    // closes the connection politely, giving up quietly if the engine doesn't answer
    ~EngineClient();

    EngineClient(const EngineClient&) = delete;
    EngineClient& operator=(const EngineClient&) = delete;

    // sends a request and returns its result, skipping events that arrive first; params must be
    // null (left out), an object or an array; throws CommandError for an error reply and
    // boost::system::system_error on failure or timeout
    boost::json::value call(std::string_view method, boost::json::value params = nullptr);

private:
    // runs the operations started on ioc_ until they finish; the stream's deadline bounds them
    void run_pending();

    boost::asio::io_context ioc_;
    boost::beast::websocket::stream<boost::beast::tcp_stream> ws_;
    std::chrono::steady_clock::duration timeout_;
    std::int64_t next_id_ = 1;
};

} // namespace sentiment::ipc

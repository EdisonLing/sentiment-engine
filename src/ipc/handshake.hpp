// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/beast/http.hpp>

#include <string_view>

namespace sentiment::ipc {

// http request a client sends to open a websocket; a handshake has no body
using HandshakeRequest = boost::beast::http::request<boost::beast::http::empty_body>;

// outcome of checking a client's handshake
enum class HandshakeVerdict {
    accepted,
    not_websocket,  // a plain http request, not a websocket upgrade
    browser_origin, // has an Origin header, which only browsers send; web pages must never reach the engine
    missing_token,  // no Authorization header
    wrong_token,    // Authorization is not "Bearer <token>" with the engine's token
};

// decides whether a handshake may become a session; token is the secret from the discovery file
HandshakeVerdict check_handshake(const HandshakeRequest& request, std::string_view token);

// short reason for a verdict, for logs and rejection replies; never contains the token
std::string_view describe(HandshakeVerdict verdict);

} // namespace sentiment::ipc

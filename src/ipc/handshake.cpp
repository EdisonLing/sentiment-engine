// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/handshake.hpp"

#include <boost/beast/websocket/rfc6455.hpp>

#include <cstddef>
#include <string_view>

namespace http = boost::beast::http;
namespace websocket = boost::beast::websocket;

namespace sentiment::ipc {

namespace {

// compares every character even after a mismatch, so the time taken doesn't reveal how much
// of a guess was right; only the length can leak, and the token length is not a secret
bool constant_time_equal(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        difference |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return difference == 0;
}

} // namespace

// checks the upgrade, then the origin, then the token
HandshakeVerdict check_handshake(const HandshakeRequest& request, std::string_view token)
{
    if (!websocket::is_upgrade(request)) {
        return HandshakeVerdict::not_websocket;
    }
    // checked before the token, so a web page can't even probe whether a guess was right
    if (request.find(http::field::origin) != request.end()) {
        return HandshakeVerdict::browser_origin;
    }

    const auto authorization = request.find(http::field::authorization);
    if (authorization == request.end()) {
        return HandshakeVerdict::missing_token;
    }
    constexpr std::string_view kScheme = "Bearer ";
    const std::string_view value{authorization->value().data(), authorization->value().size()};
    if (!value.starts_with(kScheme)) {
        return HandshakeVerdict::wrong_token;
    }
    return constant_time_equal(value.substr(kScheme.size()), token)
        ? HandshakeVerdict::accepted
        : HandshakeVerdict::wrong_token;
}

// short reason for a verdict
std::string_view describe(HandshakeVerdict verdict)
{
    switch (verdict) {
    case HandshakeVerdict::accepted:
        return "accepted";
    case HandshakeVerdict::not_websocket:
        return "not a websocket upgrade";
    case HandshakeVerdict::browser_origin:
        return "browser origins are not allowed";
    case HandshakeVerdict::missing_token:
        return "missing bearer token";
    case HandshakeVerdict::wrong_token:
        return "wrong bearer token";
    }
    return "unknown";
}

} // namespace sentiment::ipc

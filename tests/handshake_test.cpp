// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/handshake.hpp"

#include <boost/beast/http.hpp>
#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace http = boost::beast::http;
using sentiment::ipc::check_handshake;
using sentiment::ipc::HandshakeRequest;
using sentiment::ipc::HandshakeVerdict;

namespace {

constexpr std::string_view kToken = "0123456789abcdef";

// a valid websocket upgrade request carrying the given Authorization value
HandshakeRequest upgrade_request(const std::string& authorization)
{
    HandshakeRequest request{http::verb::get, "/", 11};
    request.set(http::field::host, "127.0.0.1");
    request.set(http::field::upgrade, "websocket");
    request.set(http::field::connection, "Upgrade");
    request.set(http::field::sec_websocket_key, "dGhlIHNhbXBsZSBub25jZQ==");
    request.set(http::field::sec_websocket_version, "13");
    request.set(http::field::authorization, authorization);
    return request;
}

// a valid upgrade request with the correct bearer token
HandshakeRequest authorized_request()
{
    return upgrade_request("Bearer " + std::string{kToken});
}

} // namespace

TEST(Handshake, AcceptsCorrectToken)
{
    EXPECT_EQ(check_handshake(authorized_request(), kToken), HandshakeVerdict::accepted);
}

TEST(Handshake, RejectsMissingToken)
{
    auto request = authorized_request();
    request.erase(http::field::authorization);
    EXPECT_EQ(check_handshake(request, kToken), HandshakeVerdict::missing_token);
}

TEST(Handshake, RejectsWrongTokenOfSameLength)
{
    EXPECT_EQ(check_handshake(upgrade_request("Bearer 0123456789abcdeX"), kToken),
              HandshakeVerdict::wrong_token);
}

// guards against: a comparison that stops at the shorter string, accepting part of the token
// expected: a prefix of the real token is rejected
// how: send the token minus its last character
// note: the constant-time property itself can't be checked by a unit test
TEST(Handshake, RejectsPrefixOfToken)
{
    EXPECT_EQ(check_handshake(upgrade_request("Bearer 0123456789abcde"), kToken),
              HandshakeVerdict::wrong_token);
}

// guards against: a comparison that only checks the token's length worth of characters
// expected: the real token followed by extra characters is rejected
// how: send the token plus one character
TEST(Handshake, RejectsTokenWithExtraCharacters)
{
    EXPECT_EQ(check_handshake(upgrade_request("Bearer 0123456789abcdef0"), kToken),
              HandshakeVerdict::wrong_token);
}

TEST(Handshake, RejectsOtherAuthorizationScheme)
{
    EXPECT_EQ(check_handshake(upgrade_request("Basic " + std::string{kToken}), kToken),
              HandshakeVerdict::wrong_token);
}

// guards against: a web page reaching the engine through the user's browser
// expected: any Origin header is rejected, even alongside the correct token
// how: add an Origin header to an otherwise valid request
TEST(Handshake, RejectsBrowserOriginEvenWithCorrectToken)
{
    auto request = authorized_request();
    request.set(http::field::origin, "https://example.com");
    EXPECT_EQ(check_handshake(request, kToken), HandshakeVerdict::browser_origin);
}

// guards against: checking the Origin value instead of its presence (e.g. allowing "null")
// expected: an empty Origin header is still rejected
// how: add an Origin header with an empty value
TEST(Handshake, RejectsEmptyOriginHeader)
{
    auto request = authorized_request();
    request.set(http::field::origin, "");
    EXPECT_EQ(check_handshake(request, kToken), HandshakeVerdict::browser_origin);
}

TEST(Handshake, RejectsPlainHttpRequest)
{
    auto request = authorized_request();
    request.erase(http::field::upgrade);
    request.erase(http::field::connection);
    EXPECT_EQ(check_handshake(request, kToken), HandshakeVerdict::not_websocket);
}

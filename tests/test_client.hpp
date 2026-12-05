// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace sentiment::test {

// token every test server expects and every test client sends unless a test says otherwise
inline constexpr std::string_view kTestToken = "test-token";

// blocking websocket client used by tests to talk to the server
class TestClient {
public:
    // opens the tcp connection only; call handshake() once the server side is running
    void connect(unsigned short port)
    {
        ws_.next_layer().connect({boost::asio::ip::make_address("127.0.0.1"), port});
    }

    // performs the websocket handshake with token as the bearer token; throws if declined
    void handshake(std::string_view token = kTestToken)
    {
        set_handshake_headers(token, std::nullopt);
        ws_.handshake("127.0.0.1", "/");
    }

    // performs the handshake with the given headers (nullopt leaves one out) and returns the
    // server's http status instead of throwing; 101 means the websocket was accepted
    boost::beast::http::status try_handshake(std::optional<std::string_view> token,
                                             std::optional<std::string_view> origin = std::nullopt)
    {
        set_handshake_headers(token, origin);
        boost::beast::websocket::response_type response;
        boost::beast::error_code ec;
        ws_.handshake(response, "127.0.0.1", "/", ec);
        return response.result();
    }

    // connects and performs the handshake
    void open(unsigned short port, std::string_view token = kTestToken)
    {
        connect(port);
        handshake(token);
    }

    // sends one text message
    void send(std::string_view message)
    {
        ws_.text(true);
        ws_.write(boost::asio::buffer(message.data(), message.size()));
    }

    // reads one message
    std::string read()
    {
        boost::beast::flat_buffer buffer;
        ws_.read(buffer);
        return boost::beast::buffers_to_string(buffer.data());
    }

    // returns once the server side is serving this client. the handshake ends for the client
    // before the server has marked the session open, and until then a push is dropped and a close
    // just cuts the connection, so a test that does either from its own thread calls this first.
    // needs a server that echoes messages
    void wait_until_served()
    {
        send("served?");
        read();
    }

    // underlying stream, for tests that need lower-level control
    boost::beast::websocket::stream<boost::asio::ip::tcp::socket>& stream()
    {
        return ws_;
    }

private:
    // adds the Authorization and Origin headers to the next handshake
    void set_handshake_headers(std::optional<std::string_view> token,
                               std::optional<std::string_view> origin)
    {
        // the decorator runs later, so it keeps its own copies of the header values
        std::optional<std::string> token_copy;
        std::optional<std::string> origin_copy;
        if (token) {
            token_copy.emplace(*token);
        }
        if (origin) {
            origin_copy.emplace(*origin);
        }
        ws_.set_option(boost::beast::websocket::stream_base::decorator(
            [token = std::move(token_copy), origin = std::move(origin_copy)](
                boost::beast::websocket::request_type& request) {
                if (token) {
                    request.set(boost::beast::http::field::authorization, "Bearer " + *token);
                }
                if (origin) {
                    request.set(boost::beast::http::field::origin, *origin);
                }
            }));
    }

    boost::asio::io_context ioc_;
    boost::beast::websocket::stream<boost::asio::ip::tcp::socket> ws_{ioc_};
};

} // namespace sentiment::test

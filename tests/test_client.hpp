#pragma once

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>

#include <string>

namespace sentiment::test {

// blocking websocket client used by tests to talk to the server
class TestClient {
public:
    // opens the tcp connection only; call handshake() once the server side is running
    void connect(unsigned short port)
    {
        ws_.next_layer().connect({boost::asio::ip::make_address("127.0.0.1"), port});
    }

    // performs the websocket handshake over the open connection
    void handshake()
    {
        ws_.handshake("127.0.0.1", "/");
    }

    // connects and performs the handshake
    void open(unsigned short port)
    {
        connect(port);
        handshake();
    }

    // sends one text message
    void send(const std::string& message)
    {
        ws_.text(true);
        ws_.write(boost::asio::buffer(message));
    }

    // reads one message
    std::string read()
    {
        boost::beast::flat_buffer buffer;
        ws_.read(buffer);
        return boost::beast::buffers_to_string(buffer.data());
    }

    // underlying stream, for tests that need lower-level control
    boost::beast::websocket::stream<boost::asio::ip::tcp::socket>& stream()
    {
        return ws_;
    }

private:
    boost::asio::io_context ioc_;
    boost::beast::websocket::stream<boost::asio::ip::tcp::socket> ws_{ioc_};
};

} // namespace sentiment::test

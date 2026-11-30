#pragma once

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace sentiment::ipc {

// turns one incoming message into its reply (the translator in the engine)
using MessageHandler = std::function<std::string(std::string_view message)>;

// commands are small; anything bigger is a broken or hostile client
inline constexpr std::size_t kMaxMessageBytes = 64 * 1024;

// one connected client: reads messages and queues replies/pushes
class Session : public std::enable_shared_from_this<Session> {
public:
    // takes ownership of an accepted socket; handler turns each message into a reply
    Session(boost::asio::ip::tcp::socket socket, MessageHandler handler);

    // sets timeouts and limits, then starts the websocket handshake
    void run();

    // queues a message to the client (replies and engine event pushes); safe to call from any thread
    void send(std::string message);

private:
    // handshake finished: start the read loop, or drop the client on failure
    void on_accept(boost::beast::error_code ec);

    // starts waiting for the next message
    void do_read();

    // message arrived: get the reply from the handler, queue it, read again
    void on_read(boost::beast::error_code ec, std::size_t bytes);

    // starts writing the front of the queue
    void do_write();

    // write finished: drop it from the queue and write the next one if any
    void on_write(boost::beast::error_code ec, std::size_t bytes);

    boost::beast::websocket::stream<boost::beast::tcp_stream> ws_;
    boost::beast::flat_buffer buffer_;
    std::deque<std::string> write_queue_;
    MessageHandler handler_;
};

// accepts clients and starts a session for each
class Listener : public std::enable_shared_from_this<Listener> {
public:
    // binds to endpoint without address reuse (port 0 lets the OS pick a free port); throws if
    // the address can't be bound; handler is given to every session
    Listener(boost::asio::io_context& ioc, boost::asio::ip::tcp::endpoint endpoint,
             MessageHandler handler);

    // starts accepting clients
    void run();

    // port actually bound (useful after binding port 0)
    unsigned short port() const;

private:
    // starts waiting for the next client
    void do_accept();

    // client connected: start a session for it, then accept again
    void on_accept(boost::beast::error_code ec, boost::asio::ip::tcp::socket socket);

    boost::asio::ip::tcp::acceptor acceptor_;
    MessageHandler handler_;
};

} // namespace sentiment::ipc

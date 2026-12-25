// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ipc/handshake.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::ipc {

// sends a reply to the client a message came from; safe to call from any thread, and dropped if
// that client is gone by then
using ReplySender = std::function<void(std::string reply)>;

// handles one incoming message (the translator in the engine); calls reply at most once, before
// returning or later from any thread, and not at all for a message that needs no reply
using MessageHandler = std::function<void(std::string_view message, ReplySender reply)>;

// commands are small; anything bigger is a broken or hostile client
inline constexpr std::size_t kMaxMessageBytes = std::size_t{64} * 1024;

// a handshake is a few hundred bytes; anything bigger is a broken or hostile client
inline constexpr std::uint32_t kMaxHandshakeBytes = 8 * 1024;

// how long a client gets to send its handshake before the connection is dropped
inline constexpr std::chrono::seconds kHandshakeTimeout{30};

// one connected client: checks its handshake, then reads messages and queues replies/pushes
class Session : public std::enable_shared_from_this<Session> {
public:
    // takes ownership of an accepted socket; only clients presenting token are accepted, and
    // handler answers each message
    Session(boost::asio::ip::tcp::socket socket, std::string token, MessageHandler handler,
            std::chrono::steady_clock::duration handshake_timeout = kHandshakeTimeout);

    // starts reading the client's handshake, with a deadline
    void run();

    // queues a message to the client (replies and engine event pushes); dropped once the session
    // is closing; safe to call from any thread
    void send(std::string message);

    // finishes sending queued messages, then closes with "going away"; done_token is held until
    // the session ends, so the caller can tell when every closed session is gone; safe to call
    // from any thread
    void close(std::shared_ptr<void> done_token = nullptr);

    // drops the connection at once without a close handshake, for clients that stop responding;
    // safe to call from any thread
    void abort();

private:
    // where the session is in its life; decides what close() and send() may do
    enum class State {
        handshake, // reading or answering the http handshake, no websocket yet
        open,      // websocket accepted, messages flowing
        closing,   // no new messages; close frame sent once the write queue is empty
    };

    // handshake request arrived: check it, then accept the websocket or reject the client
    void on_read_handshake(boost::beast::error_code ec);

    // sends an http error explaining the verdict
    void reject(HandshakeVerdict verdict);

    // rejection sent: close the connection, which ends the session
    void on_reject(boost::beast::error_code ec);

    // websocket accepted: start the read loop, or drop the client on failure
    void on_accept(boost::beast::error_code ec);

    // starts waiting for the next message
    void do_read();

    // message arrived: get the reply from the handler, queue it, read again; binary data closes
    // the connection, since every message is text
    void on_read(boost::beast::error_code ec, std::size_t bytes);

    // starts writing the front of the queue
    void do_write();

    // write finished: drop it from the queue and write the next one, or the close frame if closing
    void on_write(boost::beast::error_code ec, std::size_t bytes);

    // stops taking messages and closes with code once queued writes are sent; only one write
    // may be in flight, so the close frame waits for the queue
    void begin_close(boost::beast::websocket::close_code code);

    // sends the close frame
    void do_close();

    // close frame exchanged: nothing is left to do, so the session ends
    void on_close(boost::beast::error_code ec);

    boost::beast::websocket::stream<boost::beast::tcp_stream> ws_;
    std::string token_;
    std::chrono::steady_clock::duration handshake_timeout_;
    // separate from buffer_ so leftover handshake bytes can never mix into the first message
    boost::beast::flat_buffer handshake_buffer_;
    std::optional<boost::beast::http::request_parser<boost::beast::http::empty_body>> parser_;
    // must stay alive until the rejection's async write finishes
    boost::beast::http::response<boost::beast::http::string_body> rejection_;
    boost::beast::flat_buffer buffer_;
    std::deque<std::string> write_queue_;
    MessageHandler handler_;
    State state_ = State::handshake;
    boost::beast::websocket::close_code close_code_ = boost::beast::websocket::close_code::normal;
    std::shared_ptr<void> done_token_;
};

// accepts clients and starts a session for each
class Listener : public std::enable_shared_from_this<Listener> {
public:
    // binds to endpoint without address reuse (port 0 lets the OS pick a free port); throws if
    // the address can't be bound or token is empty; token and handler are given to every session
    Listener(boost::asio::io_context& ioc, boost::asio::ip::tcp::endpoint endpoint,
             std::string token, MessageHandler handler);

    // starts accepting clients
    void run();

    // port actually bound (useful after binding port 0)
    unsigned short port() const;

    // sends a message to every connected client; safe to call from any thread. a client still in
    // its handshake gets nothing. the message is queued behind any reply the event loop is about
    // to send, so an event a command causes never overtakes that command's reply
    void broadcast(std::string message);

    // stops accepting and closes every session; sessions still open after grace are dropped;
    // on_stopped runs on the event loop once every session has ended, and never runs if the
    // event loop is stopped first; safe to call from any thread, once
    void stop(std::chrono::steady_clock::duration grace, std::function<void()> on_stopped);

private:
    // starts waiting for the next client
    void do_accept();

    // client connected: start a session for it, then accept again
    void on_accept(boost::beast::error_code ec, boost::asio::ip::tcp::socket socket);

    boost::asio::ip::tcp::acceptor acceptor_;
    std::string token_;
    MessageHandler handler_;
    // weak, so a session that ends is freed; expired entries are pruned on each accept
    std::vector<std::weak_ptr<Session>> sessions_;
    // drops sessions still open when the stop grace period runs out
    boost::asio::steady_timer grace_timer_;
};

} // namespace sentiment::ipc

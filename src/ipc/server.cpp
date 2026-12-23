// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/server.hpp"

#include <iostream>
#include <stdexcept>
#include <utility>

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace sentiment::ipc {

namespace {

// http status a rejected client gets for each verdict
http::status rejection_status(HandshakeVerdict verdict)
{
    switch (verdict) {
    case HandshakeVerdict::browser_origin:
        return http::status::forbidden;
    case HandshakeVerdict::missing_token:
    case HandshakeVerdict::wrong_token:
        return http::status::unauthorized;
    default:
        return http::status::bad_request;
    }
}

// true for errors that mean "we ended this ourselves", which are not worth logging
bool is_own_cancellation(beast::error_code ec)
{
    return ec == net::error::operation_aborted || ec == net::error::bad_descriptor;
}

} // namespace

// takes ownership of an accepted socket
Session::Session(tcp::socket socket, std::string token, MessageHandler handler,
                 std::chrono::steady_clock::duration handshake_timeout)
    : ws_{std::move(socket)}
    , token_{std::move(token)}
    , handshake_timeout_{handshake_timeout}
    , handler_{std::move(handler)}
{
}

// reads the handshake ourselves instead of letting the websocket accept it, so it can be checked
void Session::run()
{
    // a client that connects and never finishes its handshake is dropped at this deadline
    beast::get_lowest_layer(ws_).expires_after(handshake_timeout_);

    parser_.emplace();
    parser_->header_limit(kMaxHandshakeBytes);
    http::async_read(ws_.next_layer(), handshake_buffer_, *parser_,
        [self = shared_from_this()](beast::error_code ec, std::size_t /*bytes*/) {
            self->on_read_handshake(ec);
        });
}

// handshake request arrived: check it, then accept the websocket or reject the client
void Session::on_read_handshake(beast::error_code ec)
{
    if (ec) {
        if (!is_own_cancellation(ec)) {
            std::cerr << "websocket handshake failed: " << ec.message() << "\n";
        }
        return;
    }
    if (state_ == State::closing) {
        return;
    }

    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): set before the read that ends here
    const HandshakeRequest request = parser_->release();
    const HandshakeVerdict verdict = check_handshake(request, token_);
    if (verdict != HandshakeVerdict::accepted) {
        reject(verdict);
        return;
    }

    // the websocket stream has its own timeouts from here on, so turn off the tcp_stream one
    beast::get_lowest_layer(ws_).expires_never();

    auto timeouts = websocket::stream_base::timeout::suggested(beast::role_type::server);
    timeouts.keep_alive_pings = true;
    ws_.set_option(timeouts);
    ws_.read_message_max(kMaxMessageBytes);

    ws_.async_accept(request, [self = shared_from_this()](beast::error_code ec) {
        self->on_accept(ec);
    });
}

// sends an http error explaining the verdict; the handshake deadline still covers this write
void Session::reject(HandshakeVerdict verdict)
{
    // logs only the verdict, never the token or what the client sent
    std::cerr << "websocket handshake rejected: " << describe(verdict) << "\n";

    rejection_.result(rejection_status(verdict));
    if (rejection_.result() == http::status::unauthorized) {
        rejection_.set(http::field::www_authenticate, "Bearer");
    }
    rejection_.set(http::field::content_type, "text/plain");
    rejection_.keep_alive(false);
    rejection_.body() = describe(verdict);
    rejection_.prepare_payload();

    http::async_write(ws_.next_layer(), rejection_,
        [self = shared_from_this()](beast::error_code ec, std::size_t /*bytes*/) {
            self->on_reject(ec);
        });
}

// rejection sent: close the connection, which ends the session
void Session::on_reject(beast::error_code ec)
{
    if (ec && !is_own_cancellation(ec)) {
        std::cerr << "websocket rejection failed: " << ec.message() << "\n";
    }
    beast::error_code ignored;
    beast::get_lowest_layer(ws_).socket().shutdown(tcp::socket::shutdown_send, ignored);
}

// websocket accepted: start the read loop, or drop the client on failure
void Session::on_accept(beast::error_code ec)
{
    if (ec) {
        if (!is_own_cancellation(ec)) {
            std::cerr << "websocket handshake failed: " << ec.message() << "\n";
        }
        return;
    }
    state_ = State::open;
    do_read();
}

// starts waiting for the next message
void Session::do_read()
{
    ws_.async_read(buffer_, [self = shared_from_this()](beast::error_code ec, std::size_t bytes) {
        self->on_read(ec, bytes);
    });
}

// message arrived: get the reply from the handler, queue it, read again
void Session::on_read(beast::error_code ec, std::size_t /*bytes*/)
{
    if (ec == websocket::error::closed) {
        return;
    }
    if (ec) {
        if (!is_own_cancellation(ec)) {
            std::cerr << "websocket read failed: " << ec.message() << "\n";
        }
        return;
    }

    // while closing, late messages get no reply; reading continues so the close can complete
    if (state_ == State::closing) {
        buffer_.consume(buffer_.size());
        do_read();
        return;
    }

    // closing here keeps the transport independent of the message format above it
    if (!ws_.got_text()) {
        begin_close(websocket::close_code::unknown_data);
        return;
    }

    // the reply may come later from another thread; the sender holds only a weak pointer, so a
    // late reply to a closed session is dropped instead of keeping the session alive
    const std::string message = beast::buffers_to_string(buffer_.data());
    buffer_.consume(buffer_.size());
    handler_(message, [weak = weak_from_this()](std::string reply) {
        if (const auto self = weak.lock()) {
            self->send(std::move(reply));
        }
    });
    do_read();
}

// queues a message to the client; safe to call from any thread
void Session::send(std::string message)
{
    net::post(ws_.get_executor(), [self = shared_from_this(), message = std::move(message)]() mutable {
        // before the websocket is open or once it is closing, there is nowhere to send to
        if (self->state_ != State::open) {
            return;
        }
        self->write_queue_.push_back(std::move(message));
        if (self->write_queue_.size() == 1) {
            self->do_write();
        }
    });
}

// closes politely after queued messages; safe to call from any thread
void Session::close(std::shared_ptr<void> done_token)
{
    net::post(ws_.get_executor(), [self = shared_from_this(), done_token = std::move(done_token)]() mutable {
        self->done_token_ = std::move(done_token);
        if (self->state_ == State::handshake) {
            // no websocket yet, so there is no close handshake to do
            self->state_ = State::closing;
            beast::get_lowest_layer(self->ws_).close();
            return;
        }
        self->begin_close(websocket::close_code::going_away);
    });
}

// drops the connection without a close handshake; pending operations fail and the session ends
void Session::abort()
{
    net::post(ws_.get_executor(), [self = shared_from_this()] {
        self->state_ = State::closing;
        beast::get_lowest_layer(self->ws_).close();
    });
}

// starts writing the front of the queue
void Session::do_write()
{
    ws_.text(true);
    ws_.async_write(net::buffer(write_queue_.front()),
        [self = shared_from_this()](beast::error_code ec, std::size_t bytes) {
            self->on_write(ec, bytes);
        });
}

// write finished: drop it from the queue and write the next one, or the close frame if closing
void Session::on_write(beast::error_code ec, std::size_t /*bytes*/)
{
    if (ec) {
        if (!is_own_cancellation(ec)) {
            std::cerr << "websocket write failed: " << ec.message() << "\n";
        }
        write_queue_.clear();
        return;
    }

    write_queue_.pop_front();
    if (!write_queue_.empty()) {
        do_write();
    } else if (state_ == State::closing) {
        do_close();
    }
}

// stops taking messages; the close frame goes out now, or after the last queued write
void Session::begin_close(websocket::close_code code)
{
    if (state_ != State::open) {
        return;
    }
    state_ = State::closing;
    close_code_ = code;
    if (write_queue_.empty()) {
        do_close();
    }
}

// sends the close frame
void Session::do_close()
{
    ws_.async_close(close_code_, [self = shared_from_this()](beast::error_code ec) {
        self->on_close(ec);
    });
}

// close frame exchanged: nothing is left to do, so the session ends
void Session::on_close(beast::error_code ec)
{
    if (ec && !is_own_cancellation(ec)) {
        std::cerr << "websocket close failed: " << ec.message() << "\n";
    }
}

// binds to endpoint without address reuse, so no other program can share the address
Listener::Listener(net::io_context& ioc, tcp::endpoint endpoint, std::string token,
                   MessageHandler handler)
    : acceptor_{ioc, endpoint, /*reuse_addr=*/false}
    , token_{std::move(token)}
    , handler_{std::move(handler)}
    , grace_timer_{ioc}
{
    // an empty token would let in any client that sends "Bearer "
    if (token_.empty()) {
        throw std::invalid_argument{"Listener: token must not be empty"};
    }
}

// starts accepting clients
void Listener::run()
{
    do_accept();
}

// port actually bound
unsigned short Listener::port() const
{
    return acceptor_.local_endpoint().port();
}

// Session::send posts again, so the message lands behind a reply that the handler running when
// this was queued posts
void Listener::broadcast(std::string message)
{
    net::post(acceptor_.get_executor(), [self = shared_from_this(), message = std::move(message)] {
        for (const auto& weak : self->sessions_) {
            if (const auto session = weak.lock()) {
                session->send(message);
            }
        }
    });
}

// closes the acceptor and every session; on_stopped runs when the last session has ended
void Listener::stop(std::chrono::steady_clock::duration grace, std::function<void()> on_stopped)
{
    net::post(acceptor_.get_executor(),
        [self = shared_from_this(), grace, on_stopped = std::move(on_stopped)]() mutable {
            beast::error_code ignored;
            self->acceptor_.close(ignored);

            // the deleter runs when the last copy is released: by this function, then by each
            // session as it ends; with no sessions that is the end of this function. it posts
            // instead of calling, because the last session may end inside a destructor, possibly
            // while the event loop is being torn down; a posted handler then never runs
            const std::shared_ptr<void> done_token{
                nullptr, [self, on_stopped = std::move(on_stopped)](void*) {
                    net::post(self->acceptor_.get_executor(), [self, on_stopped] {
                        self->grace_timer_.cancel();
                        on_stopped();
                    });
                }};

            for (const auto& weak : self->sessions_) {
                if (const auto session = weak.lock()) {
                    session->close(done_token);
                }
            }

            // a client that never answers the close frame would hold the engine open forever
            self->grace_timer_.expires_after(grace);
            self->grace_timer_.async_wait([self](beast::error_code ec) {
                if (ec) {
                    return;
                }
                for (const auto& weak : self->sessions_) {
                    if (const auto session = weak.lock()) {
                        session->abort();
                    }
                }
            });
        });
}

// starts waiting for the next client
void Listener::do_accept()
{
    acceptor_.async_accept([self = shared_from_this()](beast::error_code ec, tcp::socket socket) {
        self->on_accept(ec, std::move(socket));
    });
}

// client connected: start a session for it, then accept again
void Listener::on_accept(beast::error_code ec, tcp::socket socket)
{
    // a closed acceptor means stop() ran; a client accepted just before is dropped with the socket
    if (ec == net::error::operation_aborted || !acceptor_.is_open()) {
        return;
    }
    if (ec) {
        std::cerr << "accept failed: " << ec.message() << "\n";
    } else {
        std::erase_if(sessions_, [](const std::weak_ptr<Session>& weak) { return weak.expired(); });
        auto session = std::make_shared<Session>(std::move(socket), token_, handler_);
        sessions_.push_back(session);
        session->run();
    }
    do_accept();
}

} // namespace sentiment::ipc

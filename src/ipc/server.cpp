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
        std::cerr << "websocket handshake failed: " << ec.message() << "\n";
        return;
    }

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
    if (ec) {
        std::cerr << "websocket rejection failed: " << ec.message() << "\n";
    }
    beast::error_code ignored;
    beast::get_lowest_layer(ws_).socket().shutdown(tcp::socket::shutdown_send, ignored);
}

// websocket accepted: start the read loop, or drop the client on failure
void Session::on_accept(beast::error_code ec)
{
    if (ec) {
        std::cerr << "websocket handshake failed: " << ec.message() << "\n";
        return;
    }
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
        std::cerr << "websocket read failed: " << ec.message() << "\n";
        return;
    }

    // closing here keeps the transport independent of the message format above it
    if (!ws_.got_text()) {
        ws_.async_close(websocket::close_code::unknown_data,
            [self = shared_from_this()](beast::error_code ec) { self->on_close(ec); });
        return;
    }

    std::optional<std::string> reply = handler_(beast::buffers_to_string(buffer_.data()));
    buffer_.consume(buffer_.size());

    if (reply) {
        send(std::move(*reply));
    }
    do_read();
}

// close frame exchanged: nothing is left to do, so the session ends
void Session::on_close(beast::error_code ec)
{
    if (ec) {
        std::cerr << "websocket close failed: " << ec.message() << "\n";
    }
}

// queues a message to the client; safe to call from any thread
void Session::send(std::string message)
{
    net::post(ws_.get_executor(), [self = shared_from_this(), message = std::move(message)]() mutable {
        self->write_queue_.push_back(std::move(message));
        if (self->write_queue_.size() == 1) {
            self->do_write();
        }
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

// write finished: drop it from the queue and write the next one if any
void Session::on_write(beast::error_code ec, std::size_t /*bytes*/)
{
    if (ec) {
        std::cerr << "websocket write failed: " << ec.message() << "\n";
        write_queue_.clear();
        return;
    }

    write_queue_.pop_front();
    if (!write_queue_.empty()) {
        do_write();
    }
}

// binds to endpoint without address reuse, so no other program can share the address
Listener::Listener(net::io_context& ioc, tcp::endpoint endpoint, std::string token,
                   MessageHandler handler)
    : acceptor_{ioc, endpoint, /*reuse_addr=*/false}
    , token_{std::move(token)}
    , handler_{std::move(handler)}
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
    if (ec == net::error::operation_aborted) {
        return;
    }
    if (ec) {
        std::cerr << "accept failed: " << ec.message() << "\n";
    } else {
        std::make_shared<Session>(std::move(socket), token_, handler_)->run();
    }
    do_accept();
}

} // namespace sentiment::ipc

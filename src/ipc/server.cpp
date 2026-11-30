#include "ipc/server.hpp"

#include <iostream>
#include <utility>

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace sentiment::ipc {

// takes ownership of an accepted socket
Session::Session(tcp::socket socket, MessageHandler handler)
    : ws_{std::move(socket)}
    , handler_{std::move(handler)}
{
}

// sets timeouts and limits, then starts the websocket handshake
void Session::run()
{
    // the websocket stream has its own timeouts, so turn off the tcp_stream one
    beast::get_lowest_layer(ws_).expires_never();

    auto timeouts = websocket::stream_base::timeout::suggested(beast::role_type::server);
    timeouts.keep_alive_pings = true;
    ws_.set_option(timeouts);
    ws_.read_message_max(kMaxMessageBytes);

    ws_.async_accept([self = shared_from_this()](beast::error_code ec) {
        self->on_accept(ec);
    });
}

// handshake finished: start the read loop, or drop the client on failure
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

    std::string reply = ws_.got_text()
        ? handler_(beast::buffers_to_string(buffer_.data()))
        : "error: expected a text message";
    buffer_.consume(buffer_.size());

    send(std::move(reply));
    do_read();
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
Listener::Listener(net::io_context& ioc, tcp::endpoint endpoint, MessageHandler handler)
    : acceptor_{ioc, endpoint, /*reuse_addr=*/false}
    , handler_{std::move(handler)}
{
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
        std::make_shared<Session>(std::move(socket), handler_)->run();
    }
    do_accept();
}

} // namespace sentiment::ipc

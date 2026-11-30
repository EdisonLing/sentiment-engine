#include "ipc/ping_server.hpp"

#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>

#include <iostream>

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace sentiment::ipc {

std::string handle_message(std::string_view message)
{
    if (message == "ping") {
        return "pong";
    }
    return "unknown: " + std::string{message};
}

void run_session(tcp::socket socket)
{
    try {
        websocket::stream<tcp::socket> ws{std::move(socket)};
        ws.accept();

        beast::flat_buffer buffer;
        for (;;) {
            ws.read(buffer);
            std::string reply = handle_message(beast::buffers_to_string(buffer.data()));
            buffer.consume(buffer.size());

            ws.text(true);
            ws.write(net::buffer(reply));
        }
    } catch (const beast::system_error& e) {
        if (e.code() != websocket::error::closed) {
            std::cerr << "session error: " << e.what() << "\n";
        }
    }
}

} // namespace sentiment::ipc

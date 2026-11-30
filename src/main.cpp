#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>

#include <iostream>
#include <string>

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

constexpr unsigned short kPort = 8765;

// handles one connected client until it disconnects
void run_session(tcp::socket socket)
{
    try {
        websocket::stream<tcp::socket> ws{std::move(socket)};
        ws.accept();

        beast::flat_buffer buffer;
        for (;;) {
            ws.read(buffer);
            std::string message = beast::buffers_to_string(buffer.data());
            buffer.consume(buffer.size());

            std::string reply = (message == "ping") ? "pong" : "unknown: " + message;
            ws.text(true);
            ws.write(net::buffer(reply));
        }
    } catch (const beast::system_error& e) {
        if (e.code() != websocket::error::closed) {
            std::cerr << "session error: " << e.what() << "\n";
        }
    }
}

} // namespace

int main()
{
    try {
        net::io_context ioc;
        tcp::endpoint endpoint{net::ip::make_address("127.0.0.1"), kPort};
        tcp::acceptor acceptor{ioc, endpoint, /*reuse_addr=*/false};

        std::cout << "sentiment-engine listening on ws://127.0.0.1:" << kPort << "\n";

        for (;;) {
            tcp::socket socket{ioc};
            acceptor.accept(socket);
            std::cout << "client connected\n";
            run_session(std::move(socket));
            std::cout << "client disconnected\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}

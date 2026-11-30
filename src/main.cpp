#include "ipc/ping_server.hpp"

#include <boost/asio/ip/tcp.hpp>

#include <iostream>

namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

constexpr unsigned short kPort = 8765;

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
            sentiment::ipc::run_session(std::move(socket));
            std::cout << "client disconnected\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}

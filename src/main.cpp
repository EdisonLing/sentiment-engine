#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "platform/secure_random.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/signal_set.hpp>

#include <csignal>
#include <cstddef>
#include <iostream>
#include <memory>
#include <string_view>

namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

constexpr unsigned short kPort = 8765;

// 32 random bytes can't be guessed
constexpr std::size_t kTokenBytes = 32;

} // namespace

// starts the IPC server and runs the event loop until Ctrl+C or a termination signal
int main()
{
    try {
        net::io_context ioc;
        sentiment::ipc::Translator translator;

        auto listener = std::make_shared<sentiment::ipc::Listener>(
            ioc, tcp::endpoint{net::ip::make_address("127.0.0.1"), kPort},
            sentiment::platform::secure_random_hex(kTokenBytes),
            [&translator](std::string_view message) { return translator.handle(message); });
        listener->run();

        net::signal_set signals{ioc, SIGINT, SIGTERM};
        signals.async_wait([&ioc](const boost::system::error_code&, int) {
            std::cout << "shutting down\n";
            ioc.stop();
        });

        std::cout << "sentiment-engine listening on ws://127.0.0.1:" << listener->port() << "\n";
        ioc.run();
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}

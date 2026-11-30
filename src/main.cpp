#include "ipc/discovery.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "platform/filesystem.hpp"
#include "platform/instance_lock.hpp"
#include "platform/process.hpp"
#include "platform/secure_random.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/signal_set.hpp>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

// dev and release builds use separate names, so a dev engine never collides with an installed one
#ifdef SENTIMENT_DEV_BUILD
constexpr std::string_view kInstanceLockName = "Sentiment.Engine.Dev";
constexpr std::string_view kDiscoveryFileName = "engine-dev.json";
#else
constexpr std::string_view kInstanceLockName = "Sentiment.Engine";
constexpr std::string_view kDiscoveryFileName = "engine.json";
#endif

// 32 random bytes can't be guessed
constexpr std::size_t kTokenBytes = 32;

// how long clients get to close politely on shutdown before they are dropped
constexpr std::chrono::seconds kShutdownGrace{5};

} // namespace

// takes the single-instance lock, starts the IPC server on a free port, publishes how to reach
// it, and runs the event loop until a shutdown finishes
int main()
{
    try {
        // declared first so it's released last, after the discovery file is removed
        const sentiment::platform::InstanceLock lock{std::string{kInstanceLockName}};
        if (!lock.acquired()) {
            std::cerr << "sentiment-engine is already running\n";
            return 1;
        }

        net::io_context ioc;
        sentiment::ipc::Translator translator;
        const std::string token = sentiment::platform::secure_random_hex(kTokenBytes);

        auto listener = std::make_shared<sentiment::ipc::Listener>(
            ioc, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0}, token,
            [&translator](std::string_view message) { return translator.handle(message); });
        listener->run();

        // written only once the server is listening, so clients never find a dead port
        const sentiment::ipc::DiscoveryFile discovery{
            sentiment::platform::local_app_data_dir() / "Sentiment" / kDiscoveryFileName,
            {.port = listener->port(),
             .token = token,
             .pid = sentiment::platform::current_process_id(),
             .protocol = sentiment::ipc::kProtocolVersion}};

        // the first signal closes clients politely and the loop ends once they are gone; a
        // second signal stops at once
        net::signal_set signals{ioc, SIGINT, SIGTERM};
        signals.async_wait([&](const boost::system::error_code& ec, int) {
            if (ec) {
                return;
            }
            std::cout << "shutting down" << std::endl;
            signals.async_wait([&ioc](const boost::system::error_code& ec, int) {
                if (!ec) {
                    ioc.stop();
                }
            });
            listener->stop(kShutdownGrace, [&signals] { signals.cancel(); });
        });

        // the token is never printed; clients read it from the discovery file. flushed so the
        // message shows up right away even when output is redirected to a file
        std::cout << "sentiment-engine listening on ws://127.0.0.1:" << listener->port() << "\n"
                  << "discovery file: %LOCALAPPDATA%\\Sentiment\\" << kDiscoveryFileName << std::endl;
        ioc.run();
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}

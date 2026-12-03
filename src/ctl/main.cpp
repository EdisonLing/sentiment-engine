// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctl/control.hpp"
#include "ipc/discovery.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

// controls the running engine for this build type (dev or release) from the terminal
int main(int argc, char* argv[])
{
    try {
        if (argc >= 2 && std::string_view{argv[1]} == "watch") {
            std::size_t count = 0;
            std::chrono::seconds timeout{0};
            for (int i = 2; i < argc; i += 2) {
                const std::string_view option = argv[i];
                if (i + 1 >= argc || (option != "--count" && option != "--timeout")) {
                    std::cerr << "usage: sentiment-ctl watch [--count <n>] [--timeout <seconds>]\n";
                    return 2;
                }
                const unsigned long value = std::stoul(argv[i + 1]);
                if (option == "--count") {
                    count = value;
                } else {
                    timeout = std::chrono::seconds{value};
                }
            }
            return sentiment::ctl::watch_events(sentiment::ipc::default_discovery_path(), count, timeout,
                                                std::cout, std::cerr);
        }
        const std::string_view command = argc == 2 ? argv[1] : "";
        return sentiment::ctl::run_command(command, sentiment::ipc::default_discovery_path(),
                                           std::cout, std::cerr);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctl/control.hpp"
#include "ipc/discovery.hpp"

#include <exception>
#include <iostream>
#include <string_view>

// controls the running engine for this build type (dev or release) from the terminal
int main(int argc, char* argv[])
{
    try {
        const std::string_view command = argc == 2 ? argv[1] : "";
        return sentiment::ctl::run_command(command, sentiment::ipc::default_discovery_path(),
                                           std::cout, std::cerr);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}

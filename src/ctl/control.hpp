// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <ostream>
#include <string_view>

namespace sentiment::ctl {

// runs one sentiment-ctl command ("ping" or "stop") against the engine whose discovery file is
// at discovery_path, printing results to out and problems to err. returns the process exit code:
// 0 success (stop also when no engine is running), 1 failure or (ping) not running, 2 bad usage
int run_command(std::string_view command, const std::filesystem::path& discovery_path,
                std::ostream& out, std::ostream& err);

} // namespace sentiment::ctl

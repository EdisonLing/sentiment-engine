// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <ostream>
#include <string_view>

namespace sentiment::ctl {

// runs one sentiment-ctl command (ping, stop, status, arm, disarm, save, start-recording or
// stop-recording) against the engine whose discovery file is at discovery_path, printing results
// to out and problems to err. returns the process exit code: 0 success (stop also when no engine
// is running), 1 failure, an engine refusal or (every command but stop) not running, 2 bad usage
int run_command(std::string_view command, const std::filesystem::path& discovery_path,
                std::ostream& out, std::ostream& err);

// prints each event the engine pushes as one line of json, until count events have arrived (0 for
// no limit) or timeout has passed (0 for no limit). returns 0 if the count was reached or there was
// no limit, 1 otherwise, including when no engine is running or it goes away
int watch_events(const std::filesystem::path& discovery_path, std::size_t count, std::chrono::seconds timeout,
                 std::ostream& out, std::ostream& err);

} // namespace sentiment::ctl

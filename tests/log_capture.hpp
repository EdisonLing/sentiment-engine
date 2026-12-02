// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/obs_context.hpp"

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::test {

// keeps every libobs log line; libobs logs from its own threads, so lines are locked
class LogCapture {
public:
    // a handler for ObsContext that appends to this capture
    obs::LogHandler handler()
    {
        return [this](int, std::string_view message) {
            const std::scoped_lock lock{mutex_};
            lines_.emplace_back(message);
        };
    }

    // true if any line contains text
    bool contains(std::string_view text) const
    {
        const std::scoped_lock lock{mutex_};
        for (const std::string& line : lines_) {
            if (line.find(text) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::string> lines_;
};

} // namespace sentiment::test

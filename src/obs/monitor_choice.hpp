// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::obs {

// the monitor to capture, as a place in the list
struct MonitorChoice {
    std::size_t index = 0;
    // the chosen monitor isn't there, so the primary one stands in for it
    bool stand_in = false;

    bool operator==(const MonitorChoice&) const = default;
};

// which of these monitors to capture. a chosen id wins over the index; if that monitor isn't
// there the primary one stands in (the first, if none is said to be primary). without an id the
// index counts in the list. nothing if there is no monitor to take
std::optional<MonitorChoice> choose_monitor(const std::vector<std::string>& ids, const std::string& chosen_id,
                                            std::size_t index, const std::string& primary_id);

} // namespace sentiment::obs

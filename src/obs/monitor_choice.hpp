// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::obs {

// which of these monitors to capture. a chosen id wins over the index, and a chosen monitor that
// isn't there gives nothing rather than another monitor, which would record the wrong screen.
// without an id the index counts in the list. nothing if neither names a monitor
std::optional<std::size_t> choose_monitor(const std::vector<std::string>& ids, const std::string& chosen_id,
                                          std::size_t index);

} // namespace sentiment::obs

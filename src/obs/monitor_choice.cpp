// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/monitor_choice.hpp"

#include <algorithm>

namespace sentiment::obs {

// the id is looked for first; the index only counts when there is no id
std::optional<std::size_t> choose_monitor(const std::vector<std::string>& ids, const std::string& chosen_id,
                                          std::size_t index)
{
    if (!chosen_id.empty()) {
        const auto found = std::find(ids.begin(), ids.end(), chosen_id);
        if (found == ids.end()) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(found - ids.begin());
    }
    return index < ids.size() ? std::optional{index} : std::nullopt;
}

} // namespace sentiment::obs

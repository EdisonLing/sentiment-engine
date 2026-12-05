// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/monitor_choice.hpp"

#include <algorithm>

namespace sentiment::obs {

// the id is looked for first; the index only counts when there is no id
std::optional<MonitorChoice> choose_monitor(const std::vector<std::string>& ids, const std::string& chosen_id,
                                            std::size_t index, const std::string& primary_id)
{
    const auto place_of = [&ids](const std::string& id) {
        return static_cast<std::size_t>(std::find(ids.begin(), ids.end(), id) - ids.begin());
    };
    if (chosen_id.empty()) {
        return index < ids.size() ? std::optional{MonitorChoice{index, false}} : std::nullopt;
    }
    if (const std::size_t chosen = place_of(chosen_id); chosen < ids.size()) {
        return MonitorChoice{chosen, false};
    }
    if (ids.empty()) {
        return std::nullopt;
    }
    const std::size_t primary = place_of(primary_id);
    return MonitorChoice{primary < ids.size() ? primary : 0, true};
}

} // namespace sentiment::obs

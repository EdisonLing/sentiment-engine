// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/monitor_size.hpp"

#include "obs/capture_sources.hpp"
#include "obs/monitor_choice.hpp"
#include "platform/monitors.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace sentiment::obs {

namespace {

// the size to record this monitor at
core::PictureSize picture_size_of(const platform::MonitorInfo& monitor)
{
    return core::fit_picture_size({static_cast<std::uint32_t>(std::max(monitor.bounds.width, 0)),
                                   static_cast<std::uint32_t>(std::max(monitor.bounds.height, 0))});
}

} // namespace

// asks Windows each time, as the size can change at any moment
std::optional<core::PictureSize> monitor_picture_size(const std::string& id)
{
    for (const platform::MonitorInfo& monitor : platform::list_monitors()) {
        if (monitor.id == id) {
            return picture_size_of(monitor);
        }
    }
    return std::nullopt;
}

// Windows's list has the monitors of libobs's, in the same order, so the choice is the one that
// CaptureSources makes
std::optional<core::PictureSize> chosen_monitor_picture_size(const CaptureSettings& settings)
{
    const std::vector<platform::MonitorInfo> monitors = platform::list_monitors();
    std::vector<std::string> ids;
    ids.reserve(monitors.size());
    std::string primary;
    for (const platform::MonitorInfo& monitor : monitors) {
        ids.push_back(monitor.id);
        if (monitor.primary) {
            primary = monitor.id;
        }
    }
    const auto chosen = choose_monitor(ids, settings.monitor_id, settings.monitor_index, primary);
    return chosen ? std::optional{picture_size_of(monitors[chosen->index])} : std::nullopt;
}

} // namespace sentiment::obs

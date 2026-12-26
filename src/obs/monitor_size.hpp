// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/picture_size.hpp"

#include <optional>
#include <string>

namespace sentiment::obs {

struct CaptureSettings;

// the size to record the monitor with this id at (see core::fit_picture_size), as it is set up in
// Windows now: turned on its side, it is higher than wide. nothing if it isn't there
std::optional<core::PictureSize> monitor_picture_size(const std::string& id);

// the same for the monitor the settings choose, which needs no libobs, so the picture can be set up
// in that size to begin with. nothing if there is no monitor to capture
std::optional<core::PictureSize> chosen_monitor_picture_size(const CaptureSettings& settings);

} // namespace sentiment::obs

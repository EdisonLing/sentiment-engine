// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"

namespace sentiment::obs {

// turns the code libobs reports when an output stops (OBS_OUTPUT_* from obs-defs.h) into the
// engine's reason; codes with no matching reason become unknown
core::StopReason to_stop_reason(int obs_output_code);

} // namespace sentiment::obs

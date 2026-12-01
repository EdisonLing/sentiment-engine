// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/stop_reason.hpp"

#include <obs-defs.h>

namespace sentiment::obs {

// the streaming codes (connect failed, disconnected, invalid stream) can't come from file
// outputs, and a generic error says nothing more, so they fall to unknown
core::StopReason to_stop_reason(int obs_output_code)
{
    switch (obs_output_code) {
    case OBS_OUTPUT_SUCCESS:
        return core::StopReason::requested;
    case OBS_OUTPUT_BAD_PATH:
        return core::StopReason::bad_path;
    case OBS_OUTPUT_NO_SPACE:
        return core::StopReason::disk_full;
    case OBS_OUTPUT_ENCODE_ERROR:
        return core::StopReason::encoder_failed;
    case OBS_OUTPUT_UNSUPPORTED:
        return core::StopReason::unsupported;
    default:
        return core::StopReason::unknown;
    }
}

} // namespace sentiment::obs

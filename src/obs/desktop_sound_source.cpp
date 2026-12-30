// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/desktop_sound_source.hpp"

#include "obs/process_sound_capture.hpp"
#include "platform/process.hpp"

#include <obs.h>

#include <cstdint>
#include <vector>

namespace sentiment::obs {

// libobs copies the description; its callbacks are C, so nothing may be thrown through them
void register_desktop_sound_source()
{
    obs_source_info info{};
    info.id = kDesktopSoundSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
    info.get_name = [](void*) { return "Desktop sound without the engine's own"; };
    info.create = [](obs_data_t*, obs_source_t* source) -> void* {
        try {
            return new ProcessSoundCapture{
                source, "the desktop sound", ProcessSound::all_but,
                [own = platform::current_process_id()](const std::vector<std::uint32_t>&) { return std::vector{own}; }};
        } catch (...) {
            return nullptr;
        }
    };
    info.destroy = [](void* data) { delete static_cast<ProcessSoundCapture*>(data); };
    obs_register_source(&info);
}

// both sources need the same of Windows
bool desktop_sound_source_available()
{
    return process_sound_available();
}

} // namespace sentiment::obs

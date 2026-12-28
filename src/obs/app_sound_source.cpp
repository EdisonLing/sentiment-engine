// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/app_sound_source.hpp"

#include "obs/app_audio.hpp"
#include "obs/process_sound_capture.hpp"
#include "platform/processes.hpp"

#include <obs.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sentiment::obs {

// libobs copies the description; its callbacks are C, so nothing may be thrown through them
void register_app_sound_source()
{
    obs_source_info info{};
    info.id = kAppSoundSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
    info.get_name = [](void*) { return "Sound of one program"; };
    info.create = [](obs_data_t* settings, obs_source_t* source) -> void* {
        try {
            std::string program = obs_data_get_string(settings, kAppSoundProgram);
            std::string what = "the sound of " + program;
            return new ProcessSoundCapture{
                source, std::move(what), ProcessSound::only,
                [program = std::move(program)](const std::vector<std::uint32_t>& current) {
                    return choose_app_processes(platform::list_processes(), program, current);
                }};
        } catch (...) {
            return nullptr;
        }
    };
    info.destroy = [](void* data) { delete static_cast<ProcessSoundCapture*>(data); };
    obs_register_source(&info);
}

} // namespace sentiment::obs

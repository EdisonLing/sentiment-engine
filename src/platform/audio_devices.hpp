// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

namespace sentiment::platform {

// which way the sound goes
enum class AudioDirection {
    // speakers and headphones, whose sound is the desktop audio
    output,
    // microphones
    input,
};

// an audio device that is plugged in and enabled
struct AudioDeviceInfo {
    // the Windows endpoint id (UTF-8), which libobs uses as its device_id
    std::string id;
    // the name Windows shows, e.g. "Speakers (Realtek Audio)"; may be empty
    std::string name;
    // whether it is Windows's default for its direction
    bool is_default = false;
};

// the devices of one direction, in Windows's order; empty if Windows has no audio. safe from any
// thread
std::vector<AudioDeviceInfo> list_audio_devices(AudioDirection direction);

} // namespace sentiment::platform

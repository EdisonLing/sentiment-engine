// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <optional>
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

// a process that opened an output device to play on it
struct SoundPlayerProcess {
    std::uint32_t id = 0;
    // whether it plays now, even if that is silence, or only has the device open
    bool playing = false;

    bool operator==(const SoundPlayerProcess&) const = default;
};

// the processes that opened an output device to play on it, and may be silent now; on every device, or
// only on the one with this id. some may be named twice, and Windows's own sounds have none. nullopt if
// Windows can't say it of all, as while its audio service restarts. takes a few milliseconds, and is safe
// from any thread
std::optional<std::vector<SoundPlayerProcess>> list_sound_players(const std::string& device_id = {});

} // namespace sentiment::platform

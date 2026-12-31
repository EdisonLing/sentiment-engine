// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"
#include "platform/program_window.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct obs_scene;
struct obs_scene_item;
struct obs_source;

namespace sentiment::obs {

class DividedSound;
class ObsContext;

// what to do when the chosen monitor can't be captured (no display, or monitor_index is past the
// last one)
enum class MissingVideo {
    // the engine can't start: screen footage is the product, and a file without it should never
    // be a surprise
    fail,
    // keep going with black frames: libobs renders and encodes video either way, so recordings and
    // clips work as usual, with a black video track next to the audio
    black_video,
};

// what to do with the files of a clip or recording whose video is black because the monitor
// couldn't be captured (see MissingVideo)
enum class BlackVideoFiles {
    // the MP4 as it is, with a black video track next to the audio
    keep,
    // an M4A of the audio instead, as the picture has nothing to show
    extract_audio,
};

// what the engine captures
struct CaptureSettings {
    MissingVideo missing_video = MissingVideo::fail;
    // only used with missing_video black_video
    BlackVideoFiles black_video_files = BlackVideoFiles::keep;
    // which monitor, counted in libobs's own list of monitors from 0
    std::size_t monitor_index = 0;
    // the id of the monitor to capture (platform::MonitorInfo::id), which wins over the index;
    // empty to go by the index
    std::string monitor_id;
    // the WASAPI device ids of what the speakers play and of the microphone: "default" for
    // Windows's default one, empty for none
    std::string desktop_audio_device_id = "default";
    std::string microphone_device_id = "default";
    // takes steady noise (fans, hiss, keyboard) out of the microphone's sound before it is recorded
    bool microphone_noise_reduction = false;
    // leaves out what this process plays while desktop audio follows the default device. Windows
    // can only do that for the sound of every output device together, not just the default one.
    // needs desktop_sound_source_available()
    bool exclude_own_sound = false;
};

// what the picture shows: a window, a monitor, the window over the monitor, or neither, which is
// black. the chosen monitor alone if nothing is set
struct CapturedPicture {
    // the window to capture, 0 for none
    platform::WindowHandle window = 0;
    // whether a monitor shows where the window doesn't
    bool monitor = true;
    // the id of the monitor to show in place of the chosen one; empty for the chosen one
    std::string monitor_id;

    bool operator==(const CapturedPicture&) const = default;
};

// releases a libobs source
struct SourceRelease {
    void operator()(obs_source* source) const noexcept;
};

using SourcePtr = std::unique_ptr<obs_source, SourceRelease>;

// releases a libobs scene
struct SceneRelease {
    void operator()(obs_scene* scene) const noexcept;
};
using ScenePtr = std::unique_ptr<obs_scene, SceneRelease>;

// what libobs lists as capturable monitors, in its order, each as the name it shows (display name,
// size and position); the monitor_index of CaptureSettings counts in this list. libobs must be
// running
std::vector<std::string> monitor_names();

// the ids of the same list, which are the ids of platform::list_monitors. libobs must be running
std::vector<std::string> monitor_ids();

// the screen and audio libobs captures, connected to its video and audio channels so every output
// and encoder gets them. a device that isn't there (no microphone, no sound output) is skipped:
// libobs logs it and the rest keeps working
class CaptureSources {
public:
    // creates the sources and puts them on libobs's channels; the context proves libobs is
    // running, and must outlive this. throws std::runtime_error if a source type is missing, or
    // if the monitor can't be captured while missing_video is fail
    CaptureSources(const ObsContext& context, const CaptureSettings& settings);

    // takes the sources off the channels and releases them; libobs finishes destroying them on its
    // own threads, which ObsContext waits for before it shuts libobs down
    ~CaptureSources();

    CaptureSources(const CaptureSources&) = delete;
    CaptureSources& operator=(const CaptureSources&) = delete;

    // whether a monitor is being captured; false means black frames
    bool has_video() const;

    // the id of the chosen monitor, empty for black video. a window may be captured in its place
    std::string monitor() const;

    // whether the captured monitor stands in for a chosen one that wasn't there at the start;
    // false once a monitor has been selected
    bool standing_in() const;

    // points the capture at another monitor while libobs keeps running; the picture follows a
    // frame or two later. false if it already captured it. the id must be one of monitor_ids().
    // throws std::logic_error for black video, which has no capture to point
    bool select_monitor(const std::string& id);

    // shows this in place of what was shown while libobs keeps running; nothing happens if it
    // already was. throws std::logic_error for black video, and std::runtime_error if libobs can't
    // capture windows
    void set_picture(const CapturedPicture& picture);

    // whether the window is the one captured and its capture has a picture to show
    bool window_has_picture(platform::WindowHandle window) const;

    // what is captured of this kind: a device's id, "default", or empty for none
    std::string audio_device(core::AudioKind kind) const;

    // whether the default stands in for a chosen device that wasn't there at the start; false
    // once a device of that kind has been selected
    bool audio_standing_in(core::AudioKind kind) const;

    // captures another device of this kind while libobs keeps running; false if it already was
    // the choice. the id must be one that is there, "default" or empty
    bool select_audio_device(core::AudioKind kind, const std::string& id);

    // lets go of every sound, or captures the chosen devices and programs again, while libobs keeps running. the
    // devices stay the choice, and can be changed meanwhile. throws std::runtime_error if libobs
    // can't create a source, and then nothing is captured
    void set_sound(bool on);

    // turns the microphone's noise reduction on or off while libobs keeps running. throws
    // std::runtime_error if libobs can't create the filter
    void set_noise_reduction(bool on);

    // leaves the sound of this process out of the desktop audio, or not, while libobs keeps
    // running; see CaptureSettings::exclude_own_sound. throws std::runtime_error if libobs can't
    // create the source for it, and then nothing changes
    void set_exclude_own_sound(bool exclude);

    // captures the sound of these programs, each into the mix of its own track, in place of those
    // before, and leaves it out of the desktop audio, while libobs keeps running (see DividedSound). at
    // most kMaxAppTracks. on a Windows that can't capture by program the tracks stay silent, and the
    // desktop audio as it is. throws std::runtime_error if libobs can't create a source, and then
    // nothing changes
    void set_app_sounds(const std::vector<std::string>& programs);

    // the process of the program that is captured in the picture, 0 for none, whose sound is never left
    // out for that of others
    void set_target_process(std::uint32_t process_id);

    // scales the monitor and the window to fit the video canvas again, after ObsContext::reset_video changed it
    void fit_to_canvas();

private:
    // one of the two sounds that are captured
    struct Audio {
        // empty while nothing of this kind is captured
        SourcePtr source;
        std::string device_id;
        bool standing_in = false;
    };

    // the state of one kind
    Audio& audio(core::AudioKind kind);

    // the same, to read
    const Audio& audio(core::AudioKind kind) const;

    // the libobs type of the source that captures the id
    const char* audio_source_type(core::AudioKind kind, const std::string& id) const;

    // creates the source of the kind, on its mixes and with the filters its settings ask for
    SourcePtr create_audio_source(core::AudioKind kind, const std::string& id) const;

    // creates, repoints or removes the kind's source so it captures the id
    void point_audio(core::AudioKind kind, const std::string& id);

    // captures the programs' part of the divided sound, or lets go of it; the lock must be held
    void point_apps();

    // divides the sound anew for the programs and the chosen device; the lock must be held
    void renew_divided_sound();

    // points the monitor's source at the monitor the picture asks for; the lock must be held
    void point_monitor();

    // points the window's source at the picture's window, creating it the first time; the lock must
    // be held
    void point_window();

    // the monitor, scaled to fit the video canvas inside this scene; both empty for black video
    SourcePtr video_;
    ScenePtr scene_;
    // guards what the picture shows, which any thread may read or change
    mutable std::mutex monitor_mutex_;
    // the scene's items, which it owns: the monitor below, and the window above it
    obs_scene_item* monitor_item_ = nullptr;
    obs_scene_item* window_item_ = nullptr;
    // empty until a window is captured for the first time
    SourcePtr window_;
    CapturedPicture picture_;
    // the chosen monitor, and the one the source is pointed at
    std::string monitor_id_;
    std::string pointed_monitor_id_;
    bool standing_in_ = false;
    // guards the audio state, which any thread may read or change
    mutable std::mutex audio_mutex_;
    Audio desktop_audio_;
    Audio microphone_;
    bool microphone_noise_reduction_ = false;
    bool exclude_own_sound_ = false;
    // the programs with a track of their own and their sources, which are empty while the sound is off
    std::vector<std::string> app_programs_;
    std::vector<SourcePtr> app_sounds_;
    // what those and the desktop audio share; empty without programs
    std::shared_ptr<DividedSound> divided_;
    std::uint32_t target_process_ = 0;
    // no sound is captured while this is off, whatever is chosen
    bool sound_on_ = true;
};

} // namespace sentiment::obs

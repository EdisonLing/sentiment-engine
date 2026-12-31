// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_context.hpp"

#include "obs/desktop_sound_source.hpp"
#include "obs/divided_sound.hpp"
#include "platform/process.hpp"

#include <obs.h>
#include <util/base.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sentiment::obs {

namespace {

// set while an ObsContext exists; libobs has one global state per process
std::atomic<bool> g_context_alive = false;

// XXX(win-capture-hook-thread-joined-once): set once libobs has loaded its plugins, and never cleared:
// libobs can't be started twice in one process, because win-capture joins its start-up thread only the first time and libobs never
// unloads plugins, so a later context's thread can outlive it and read freed module data
std::atomic<bool> g_plugins_loaded = false;

// how bright white and the brightest highlight are when libobs converts between HDR and SDR, in
// nits: OBS's own defaults. libobs starts with 0 and divides by it, which makes HDR sources black
constexpr float kSdrWhiteLevel = 300.0f;
constexpr float kHdrNominalPeakLevel = 1000.0f;

// libobs types the engine creates; startup fails if a plugin that provides one didn't load
struct RequiredType {
    std::string_view id;
    std::string_view kind;
};

constexpr RequiredType kRequiredTypes[] = {
    {"replay_buffer", "output"},
    {"mp4_output", "output"},
    {"obs_x264", "encoder"},
    {"ffmpeg_aac", "encoder"},
    {"monitor_capture", "source"},
    {"wasapi_output_capture", "source"},
    {"wasapi_input_capture", "source"},
    {"noise_suppress_filter_v2", "filter"},
};

// collects the ids a libobs enum function lists
std::set<std::string, std::less<>> list_types(bool (*enum_types)(size_t, const char**))
{
    std::set<std::string, std::less<>> ids;
    const char* id = nullptr;
    for (size_t i = 0; enum_types(i, &id); ++i) {
        ids.emplace(id);
    }
    return ids;
}

// names every required type libobs doesn't know, e.g. "replay_buffer (output)"
std::vector<std::string> missing_types()
{
    const auto outputs = list_types(obs_enum_output_types);
    const auto encoders = list_types(obs_enum_encoder_types);
    const auto sources = list_types(obs_enum_input_types);
    const auto filters = list_types(obs_enum_filter_types);

    std::vector<std::string> missing;
    for (const RequiredType& type : kRequiredTypes) {
        const auto& known = type.kind == "output"    ? outputs
                            : type.kind == "encoder" ? encoders
                            : type.kind == "filter"  ? filters
                                                     : sources;
        if (!known.contains(type.id)) {
            missing.push_back(std::string{type.id} + " (" + std::string{type.kind} + ")");
        }
    }
    return missing;
}

// XXX(shutdown-destroy-queue-order): waits until libobs has finished destroying everything released so far. releasing a source only
// hands it to libobs's destruction thread, which calls the plugin's destroy, and some destroys
// (monitor_capture) queue their cleanup on the graphics thread without waiting. obs_shutdown waits
// for the graphics thread first and the destruction thread last, so that cleanup can arrive too
// late to run: the capture leaks and its library (libobs-winrt) stays loaded, and the next libobs
// start in the process crashes on it.
// waiting for the destruction thread first, then the graphics thread, closes that gap. remove once
// obs_shutdown does that itself
void wait_for_released_objects_destroyed()
{
    // false when video or audio never started (a failed start), and then there is no graphics
    // thread to wait for
    if (obs_wait_for_destroy_queue()) {
        obs_queue_task(OBS_TASK_GRAPHICS, [](void*) {}, nullptr, true);
    }
}

} // namespace

// each step that fails undoes the ones before it, so a failed start leaves no libobs state
ObsContext::ObsContext(const VideoSettings& video, LogHandler log)
    : log_{std::move(log)}
{
    if (g_context_alive.exchange(true)) {
        throw std::logic_error{"ObsContext: libobs is already running in this process"};
    }
    // XXX(win-capture-hook-thread-joined-once): refuses the second start; remove with g_plugins_loaded once OBS joins its thread
    // every time
    if (g_plugins_loaded) {
        g_context_alive = false;
        throw std::logic_error{"ObsContext: libobs can't be started twice in one process, restart the process"};
    }

    try {
        std::filesystem::current_path(platform::executable_path().parent_path());
    } catch (...) {
        g_context_alive = false;
        throw;
    }

    base_set_log_handler(&ObsContext::forward_log, this);
    if (!obs_startup("en-US", nullptr, nullptr)) {
        base_set_log_handler(nullptr, nullptr);
        g_context_alive = false;
        throw std::runtime_error{"libobs failed to start"};
    }

    try {
        reset_video(video);

        obs_audio_info oai{};
        oai.samples_per_sec = 48000;
        oai.speakers = SPEAKERS_STEREO;
        if (!obs_reset_audio(&oai)) {
            throw std::runtime_error{"libobs audio setup failed"};
        }

        // false only means some plugin failed (e.g. NVENC without an NVIDIA GPU); what the
        // engine needs is checked by type below
        g_plugins_loaded = true;
        obs_load_core_modules();
        obs_post_load_modules();
        register_desktop_sound_source();
        register_divided_sound_source();

        if (const auto missing = missing_types(); !missing.empty()) {
            std::string names;
            for (const std::string& name : missing) {
                names += (names.empty() ? "" : ", ") + name;
            }
            throw std::runtime_error{"libobs is missing " + names + "; check that its plugins are installed"};
        }
    } catch (...) {
        shut_down();
        throw;
    }
}

// libobs frees the old picture first, so it has none if the new one fails. the levels
// are set after every reset, as OBS does
void ObsContext::reset_video(const VideoSettings& video)
{
    obs_video_info ovi{};
    ovi.graphics_module = "libobs-d3d11";
    ovi.fps_num = video.fps;
    ovi.fps_den = 1;
    ovi.base_width = ovi.output_width = video.width;
    ovi.base_height = ovi.output_height = video.height;
    ovi.output_format = VIDEO_FORMAT_NV12;
    ovi.colorspace = VIDEO_CS_709;
    ovi.range = VIDEO_RANGE_PARTIAL;
    ovi.scale_type = OBS_SCALE_BICUBIC;
    ovi.gpu_conversion = true;
    if (const int result = obs_reset_video(&ovi); result != OBS_VIDEO_SUCCESS) {
        throw std::runtime_error{"libobs video setup failed (code " + std::to_string(result) + ")"};
    }
    obs_set_video_levels(kSdrWhiteLevel, kHdrNominalPeakLevel);
    video_ = video;
}

// libobs finishes its own threads before obs_shutdown returns
ObsContext::~ObsContext()
{
    shut_down();
}

// libobs logs while shutting down, so the handler stays until it's done
void ObsContext::shut_down() noexcept
{
    wait_for_released_objects_destroyed();
    obs_shutdown();
    base_set_log_handler(nullptr, nullptr);
    g_context_alive = false;
}

// formats the line exactly (measuring first, so long lines aren't cut) and hands it on; it must
// not throw, since libobs is C and calls it from its own threads
void ObsContext::forward_log(int level, const char* format, va_list args, void* context)
{
    try {
        va_list measure;
        va_copy(measure, args);
        const int length = std::vsnprintf(nullptr, 0, format, measure);
        va_end(measure);
        if (length < 0) {
            return;
        }
        std::string message(static_cast<size_t>(length), '\0');
        std::vsnprintf(message.data(), message.size() + 1, format, args);

        const auto& self = *static_cast<const ObsContext*>(context);
        if (self.log_) {
            self.log_(level, message);
        } else if (level <= LOG_WARNING) {
            std::cerr << "libobs: " << message << "\n";
        }
    } catch (...) {
        // a log line is not worth crashing for
    }
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_context.hpp"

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

    std::vector<std::string> missing;
    for (const RequiredType& type : kRequiredTypes) {
        const auto& known = type.kind == "output" ? outputs : type.kind == "encoder" ? encoders : sources;
        if (!known.contains(type.id)) {
            missing.push_back(std::string{type.id} + " (" + std::string{type.kind} + ")");
        }
    }
    return missing;
}

} // namespace

// each step that fails undoes the ones before it, so a failed start leaves no libobs state
ObsContext::ObsContext(const VideoSettings& video, LogHandler log)
    : log_{std::move(log)}
{
    if (g_context_alive.exchange(true)) {
        throw std::logic_error{"ObsContext: libobs is already running in this process"};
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

        obs_audio_info oai{};
        oai.samples_per_sec = 48000;
        oai.speakers = SPEAKERS_STEREO;
        if (!obs_reset_audio(&oai)) {
            throw std::runtime_error{"libobs audio setup failed"};
        }

        // false only means some plugin failed (e.g. NVENC without an NVIDIA GPU); what the
        // engine needs is checked by type below
        obs_load_core_modules();
        obs_post_load_modules();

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

// libobs finishes its own threads before obs_shutdown returns
ObsContext::~ObsContext()
{
    shut_down();
}

// libobs logs while shutting down, so the handler stays until it's done
void ObsContext::shut_down() noexcept
{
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

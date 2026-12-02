// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/capture_sources.hpp"

#include "obs/obs_context.hpp"

#include <obs.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace sentiment::obs {

namespace {

// libobs's output channels: one video, then audio
constexpr std::uint32_t kVideoChannel = 0;
constexpr std::uint32_t kDesktopAudioChannel = 1;
constexpr std::uint32_t kMicrophoneChannel = 2;

// the device ids of the monitors that can be captured, in libobs's order
std::vector<std::string> monitor_ids()
{
    std::vector<std::string> ids;
    obs_properties_t* properties = obs_get_source_properties("monitor_capture");
    if (properties == nullptr) {
        return ids;
    }
    if (obs_property_t* list = obs_properties_get(properties, "monitor_id")) {
        for (std::size_t i = 0; i < obs_property_list_item_count(list); ++i) {
            if (!obs_property_list_item_disabled(list, i)) {
                ids.emplace_back(obs_property_list_item_string(list, i));
            }
        }
    }
    obs_properties_destroy(properties);
    return ids;
}

// creates a source with one string setting; throws if libobs has no such source type
SourcePtr create_source(const char* type, const char* name, const char* setting, const std::string& value)
{
    obs_data_t* data = obs_data_create();
    obs_data_set_string(data, setting, value.c_str());
    SourcePtr source{obs_source_create(type, name, data, nullptr)};
    obs_data_release(data);
    if (!source) {
        throw std::runtime_error{std::string{"libobs can't create a "} + type + " source"};
    }
    return source;
}

} // namespace

// releases the source
void SourceRelease::operator()(obs_source* source) const noexcept
{
    obs_source_release(source);
}

// a failure throws before anything is on a channel, so the members release what exists
CaptureSources::CaptureSources(const ObsContext& /*context*/, const CaptureSettings& settings)
{
    const std::vector<std::string> monitors = monitor_ids();
    if (settings.monitor_index < monitors.size()) {
        video_ = create_source("monitor_capture", "sentiment monitor", "monitor_id", monitors[settings.monitor_index]);
    } else if (settings.missing_video == MissingVideo::fail) {
        throw std::runtime_error{"monitor " + std::to_string(settings.monitor_index) +
                                 " can't be captured: libobs found " + std::to_string(monitors.size()) +
                                 " monitor(s)"};
    } else {
        blog(LOG_WARNING, "no monitor %zu to capture (libobs found %zu): recording black video",
             settings.monitor_index, monitors.size());
    }

    desktop_audio_ = create_source("wasapi_output_capture", "sentiment desktop audio", "device_id", "default");
    if (!settings.microphone_device_id.empty()) {
        microphone_ = create_source("wasapi_input_capture", "sentiment microphone", "device_id",
                                    settings.microphone_device_id);
    }

    if (video_) {
        obs_set_output_source(kVideoChannel, video_.get());
    }
    obs_set_output_source(kDesktopAudioChannel, desktop_audio_.get());
    if (microphone_) {
        obs_set_output_source(kMicrophoneChannel, microphone_.get());
    }
}

// the channels hold their own references, so they are cleared first
CaptureSources::~CaptureSources()
{
    obs_set_output_source(kVideoChannel, nullptr);
    obs_set_output_source(kDesktopAudioChannel, nullptr);
    obs_set_output_source(kMicrophoneChannel, nullptr);
}

// whether a monitor is captured
bool CaptureSources::has_video() const
{
    return video_ != nullptr;
}

} // namespace sentiment::obs

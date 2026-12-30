// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/capture_sources.hpp"

#include "obs/audio_choice.hpp"
#include "obs/audio_mixes.hpp"
#include "obs/desktop_sound_source.hpp"
#include "obs/divided_sound.hpp"
#include "obs/monitor_choice.hpp"
#include "obs/process_sound_capture.hpp"
#include "platform/audio_devices.hpp"
#include "platform/monitors.hpp"

#include "obs/obs_context.hpp"

#include <obs.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sentiment::obs {

namespace {

// libobs's output channels: one video, then audio
constexpr std::uint32_t kVideoChannel = 0;
constexpr std::uint32_t kDesktopAudioChannel = 1;
constexpr std::uint32_t kMicrophoneChannel = 2;
constexpr std::uint32_t kFirstAppChannel = 3;

// what libobs lists for the monitors that can be captured, in its order
struct MonitorEntry {
    std::string id;
    std::string name;
};

// the capturable monitors
std::vector<MonitorEntry> monitor_entries()
{
    std::vector<MonitorEntry> entries;
    obs_properties_t* properties = obs_get_source_properties("monitor_capture");
    if (properties == nullptr) {
        return entries;
    }
    if (obs_property_t* list = obs_properties_get(properties, "monitor_id")) {
        for (std::size_t i = 0; i < obs_property_list_item_count(list); ++i) {
            if (!obs_property_list_item_disabled(list, i)) {
                entries.push_back({obs_property_list_item_string(list, i), obs_property_list_item_name(list, i)});
            }
        }
    }
    obs_properties_destroy(properties);
    return entries;
}

// scales the scene item to fit the video canvas, keeping its aspect ratio and centering it, so a
// monitor of any size shows whole instead of cropped to the canvas's corner
void fit_item_to_canvas(obs_sceneitem_t* item)
{
    obs_video_info video{};
    obs_get_video_info(&video);
    const vec2 canvas{static_cast<float>(video.base_width), static_cast<float>(video.base_height)};
    const vec2 center{canvas.x / 2, canvas.y / 2};
    obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
    obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
    obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
    obs_sceneitem_set_bounds(item, &canvas);
    obs_sceneitem_set_pos(item, &center);
}

// adds the source on top of the scene, fitted to the video canvas
obs_sceneitem_t* add_fitting_canvas(obs_scene* scene, obs_source* source)
{
    obs_sceneitem_t* item = obs_scene_add(scene, source);
    fit_item_to_canvas(item);
    return item;
}

// one part of the name libobs gives a window, whose parts are set apart by colons
std::string window_name_part(const std::string& text)
{
    std::string part;
    for (const char c : text) {
        if (c == '#') {
            part += "#22";
        } else if (c == ':') {
            part += "#3A";
        } else {
            part += c;
        }
    }
    return part;
}

// what libobs finds the window by. it takes no handle, so the name is read right before it is used
std::string window_setting(platform::WindowHandle window)
{
    const platform::WindowNames names = platform::window_names(window);
    return window_name_part(names.title) + ":" + window_name_part(names.class_name) + ":" +
           window_name_part(names.program);
}

// the values of libobs's settings "method" and "priority" of a window capture, which it has no names
// for outside its plugin. Windows's own capture (Windows Graphics Capture) gets the window's picture
// from Windows, also behind other windows, and loads nothing into the program
constexpr long long kWindowsGraphicsCapture = 2;
// the class has to be the same, and the closest title wins: titles change while a program runs
constexpr long long kMatchClass = 0;

// creates a source with one string setting and one switched on, each if named; throws if libobs has no
// such source type
SourcePtr create_source(const char* type, const char* name, const char* setting = nullptr,
                        const std::string& value = {}, const char* switched_on = nullptr)
{
    obs_data_t* data = obs_data_create();
    if (setting != nullptr) {
        obs_data_set_string(data, setting, value.c_str());
    }
    if (switched_on != nullptr) {
        obs_data_set_bool(data, switched_on, true);
    }
    SourcePtr source{obs_source_create(type, name, data, nullptr)};
    obs_data_release(data);
    if (!source) {
        throw std::runtime_error{std::string{"libobs can't create a "} + type + " source"};
    }
    return source;
}

// the name of the microphone's noise filter, by which it is found again
constexpr const char* kNoiseFilterName = "sentiment noise reduction";

// puts the noise filter on the microphone's source, which keeps its own reference to it. RNNoise is
// the method libobs offers that is trained on voices
void add_noise_filter(obs_source* microphone)
{
    const SourcePtr filter = create_source("noise_suppress_filter_v2", kNoiseFilterName, "method", "rnnoise");
    obs_source_filter_add(microphone, filter.get());
}

// which of Windows's devices a kind of sound comes from
platform::AudioDirection direction_of(core::AudioKind kind)
{
    return kind == core::AudioKind::desktop ? platform::AudioDirection::output : platform::AudioDirection::input;
}

} // namespace

// releases the scene
void SceneRelease::operator()(obs_scene* scene) const noexcept
{
    obs_scene_release(scene);
}

// the names of the entries
std::vector<std::string> monitor_names()
{
    std::vector<std::string> names;
    for (MonitorEntry& entry : monitor_entries()) {
        names.push_back(std::move(entry.name));
    }
    return names;
}

// the ids of the entries
std::vector<std::string> monitor_ids()
{
    std::vector<std::string> ids;
    for (MonitorEntry& entry : monitor_entries()) {
        ids.push_back(std::move(entry.id));
    }
    return ids;
}

// releases the source
void SourceRelease::operator()(obs_source* source) const noexcept
{
    obs_source_release(source);
}

// a failure throws before anything is on a channel, so the members release what exists
CaptureSources::CaptureSources(const ObsContext& /*context*/, const CaptureSettings& settings)
    : microphone_noise_reduction_{settings.microphone_noise_reduction}
    , exclude_own_sound_{settings.exclude_own_sound}
{
    const std::vector<MonitorEntry> monitors = monitor_entries();
    std::vector<std::string> ids;
    ids.reserve(monitors.size());
    for (const MonitorEntry& entry : monitors) {
        ids.push_back(entry.id);
    }
    const std::string wanted = settings.monitor_id.empty() ? "monitor " + std::to_string(settings.monitor_index)
                                                           : "the chosen monitor (" + settings.monitor_id + ")";
    std::string primary;
    for (const platform::MonitorInfo& info : platform::list_monitors()) {
        if (info.primary) {
            primary = info.id;
        }
    }
    if (const auto chosen = choose_monitor(ids, settings.monitor_id, settings.monitor_index, primary)) {
        monitor_id_ = ids[chosen->index];
        standing_in_ = chosen->stand_in;
        if (standing_in_) {
            blog(LOG_WARNING, "%s isn't connected: capturing the primary monitor instead", wanted.c_str());
        }
        // force_sdr makes a monitor in HDR look in the clip as it does on the screen, by the
        // monitor's own SDR brightness, which libobs reads again whenever HDR is turned on or off.
        // libobs's tone mapping, the default, turns white grey. it changes nothing without HDR
        video_ = create_source("monitor_capture", "sentiment monitor", "monitor_id", monitor_id_, "force_sdr");
        pointed_monitor_id_ = monitor_id_;
        scene_ = ScenePtr{obs_scene_create_private("sentiment scene")};
        monitor_item_ = add_fitting_canvas(scene_.get(), video_.get());
    } else if (settings.missing_video == MissingVideo::fail) {
        throw std::runtime_error{wanted + " can't be captured: libobs found " + std::to_string(monitors.size()) +
                                 " monitor(s)"};
    } else {
        blog(LOG_WARNING, "%s can't be captured (libobs found %zu monitors): recording black video", wanted.c_str(),
             monitors.size());
    }

    if (video_) {
        obs_set_output_source(kVideoChannel, obs_scene_get_source(scene_.get()));
    }
    for (const core::AudioKind kind : {core::AudioKind::desktop, core::AudioKind::microphone}) {
        const std::string& chosen =
            kind == core::AudioKind::desktop ? settings.desktop_audio_device_id : settings.microphone_device_id;
        std::vector<std::string> devices;
        for (const platform::AudioDeviceInfo& info : platform::list_audio_devices(direction_of(kind))) {
            devices.push_back(info.id);
        }
        const AudioChoice choice = choose_audio_device(devices, chosen);
        if (choice.stand_in) {
            blog(LOG_WARNING, "the chosen audio device (%s) isn't connected: capturing the default one instead",
                 chosen.c_str());
        }
        point_audio(kind, choice.id);
        audio(kind).standing_in = choice.stand_in;
    }
}

// the channels hold their own references, so they are cleared first
CaptureSources::~CaptureSources()
{
    obs_set_output_source(kVideoChannel, nullptr);
    obs_set_output_source(kDesktopAudioChannel, nullptr);
    obs_set_output_source(kMicrophoneChannel, nullptr);
    for (std::size_t i = 0; i < kMaxAppTracks; ++i) {
        obs_set_output_source(kFirstAppChannel + static_cast<std::uint32_t>(i), nullptr);
    }
}

// the state of one kind
CaptureSources::Audio& CaptureSources::audio(core::AudioKind kind)
{
    return kind == core::AudioKind::desktop ? desktop_audio_ : microphone_;
}

// the same, to read
const CaptureSources::Audio& CaptureSources::audio(core::AudioKind kind) const
{
    return kind == core::AudioKind::desktop ? desktop_audio_ : microphone_;
}

// a divided sound has the players of the chosen device. else only the sound of all devices can leave
// this process out, so a chosen device is captured as it is
const char* CaptureSources::audio_source_type(core::AudioKind kind, const std::string& id) const
{
    if (kind == core::AudioKind::microphone) {
        return "wasapi_input_capture";
    }
    if (divided_) {
        return kDividedSoundSourceId;
    }
    return exclude_own_sound_ && id == core::kDefaultAudioDevice ? kDesktopSoundSourceId : "wasapi_output_capture";
}

// the noise filter goes with the source, so a new microphone source gets its own
SourcePtr CaptureSources::create_audio_source(core::AudioKind kind, const std::string& id) const
{
    const bool desktop = kind == core::AudioKind::desktop;
    SourcePtr source = create_source(audio_source_type(kind, id),
                                     desktop ? "sentiment desktop audio" : "sentiment microphone", "device_id", id);
    obs_source_set_audio_mixers(source.get(),
                                1u << kCombinedMix | 1u << (desktop ? kDesktopAudioMix : kMicrophoneMix));
    if (!desktop && microphone_noise_reduction_) {
        add_noise_filter(source.get());
    }
    if (desktop && divided_) {
        start_divided_sound(source.get(), divided_, std::nullopt);
    }
    return source;
}

// libobs applies a new device to a live source, as when OBS's own setting is changed. a source of
// another type takes the old one's place on the channel
void CaptureSources::point_audio(core::AudioKind kind, const std::string& id)
{
    const bool desktop = kind == core::AudioKind::desktop;
    const std::uint32_t channel = desktop ? kDesktopAudioChannel : kMicrophoneChannel;
    Audio& state = audio(kind);
    if (id == core::kNoAudioDevice || !sound_on_) {
        obs_set_output_source(channel, nullptr);
        state.source.reset();
    } else if (state.source && std::string_view{obs_source_get_id(state.source.get())} == audio_source_type(kind, id)) {
        obs_data_t* data = obs_data_create();
        obs_data_set_string(data, "device_id", id.c_str());
        obs_source_update(state.source.get(), data);
        obs_data_release(data);
    } else {
        state.source = create_audio_source(kind, id);
        obs_set_output_source(channel, state.source.get());
    }
    state.device_id = id;
}

// a copy, so the caller holds no lock
std::string CaptureSources::audio_device(core::AudioKind kind) const
{
    const std::lock_guard lock{audio_mutex_};
    return audio(kind).device_id;
}

// read under the same lock as the id
bool CaptureSources::audio_standing_in(core::AudioKind kind) const
{
    const std::lock_guard lock{audio_mutex_};
    return audio(kind).standing_in;
}

// any selection is the user's own choice, also of the default that was standing in
bool CaptureSources::select_audio_device(core::AudioKind kind, const std::string& id)
{
    const std::lock_guard lock{audio_mutex_};
    audio(kind).standing_in = false;
    if (id == audio(kind).device_id) {
        return false;
    }
    if (kind == core::AudioKind::desktop && divided_) {
        audio(kind).device_id = id;
        renew_divided_sound();
    } else {
        point_audio(kind, id);
    }
    return true;
}

// every source is there before the first is put to use, so a failure changes nothing
void CaptureSources::point_apps()
{
    std::vector<SourcePtr> sounds;
    if (sound_on_ && divided_) {
        for (std::size_t i = 0; i < app_programs_.size(); ++i) {
            const std::string name = "sentiment sound of " + app_programs_[i];
            sounds.push_back(create_source(kDividedSoundSourceId, name.c_str()));
            obs_source_set_audio_mixers(sounds.back().get(), 1u << (kFirstAppMix + i));
            start_divided_sound(sounds.back().get(), divided_, i);
        }
    }
    for (std::size_t i = 0; i < kMaxAppTracks; ++i) {
        obs_set_output_source(kFirstAppChannel + static_cast<std::uint32_t>(i),
                              i < sounds.size() ? sounds[i].get() : nullptr);
    }
    app_sounds_ = std::move(sounds);
}

// a channel holds its source until it is given the next, so the only gap is the start of the new one
void CaptureSources::renew_divided_sound()
{
    const std::string device_id = desktop_audio_.device_id;
    divided_.reset();
    if (!app_programs_.empty() && process_sound_available()) {
        const bool one_device = device_id != core::kDefaultAudioDevice && device_id != core::kNoAudioDevice;
        divided_ = std::make_shared<DividedSound>(app_programs_, one_device ? device_id : std::string{});
        divided_->set_target(target_process_);
    }
    desktop_audio_.source.reset();
    point_audio(core::AudioKind::desktop, device_id);
    point_apps();
}

// the same programs keep their sources, and with them the sound without a gap
void CaptureSources::set_app_sounds(const std::vector<std::string>& programs)
{
    if (programs.size() > kMaxAppTracks) {
        throw std::logic_error{"more programs than audio tracks"};
    }
    const std::lock_guard lock{audio_mutex_};
    if (programs == app_programs_) {
        return;
    }
    const std::vector<std::string> before = std::exchange(app_programs_, programs);
    try {
        renew_divided_sound();
    } catch (...) {
        app_programs_ = before;
        renew_divided_sound();
        throw;
    }
}

// kept for a division that is made later
void CaptureSources::set_target_process(std::uint32_t process_id)
{
    const std::lock_guard lock{audio_mutex_};
    target_process_ = process_id;
    if (divided_) {
        divided_->set_target(process_id);
    }
}

// pointing at the same id creates the source, or lets it go
void CaptureSources::set_sound(bool on)
{
    const std::lock_guard lock{audio_mutex_};
    if (on == sound_on_) {
        return;
    }
    const auto point_all = [this] {
        for (const core::AudioKind kind : {core::AudioKind::desktop, core::AudioKind::microphone}) {
            point_audio(kind, audio(kind).device_id);
        }
        point_apps();
    };
    sound_on_ = on;
    try {
        point_all();
    } catch (...) {
        sound_on_ = false;
        point_all();
        throw;
    }
}

// a microphone that is off gets the filter when it is turned on
void CaptureSources::set_noise_reduction(bool on)
{
    const std::lock_guard lock{audio_mutex_};
    if (on == microphone_noise_reduction_) {
        return;
    }
    if (microphone_.source) {
        if (on) {
            add_noise_filter(microphone_.source.get());
        } else if (const SourcePtr filter{
                       obs_source_get_filter_by_name(microphone_.source.get(), kNoiseFilterName)}) {
            obs_source_filter_remove(microphone_.source.get(), filter.get());
        }
    }
    microphone_noise_reduction_ = on;
}

// only the default device's source depends on it, and pointing at the same id swaps that source
void CaptureSources::set_exclude_own_sound(bool exclude)
{
    const std::lock_guard lock{audio_mutex_};
    const bool before = std::exchange(exclude_own_sound_, exclude);
    if (exclude == before || desktop_audio_.device_id != core::kDefaultAudioDevice) {
        return;
    }
    try {
        point_audio(core::AudioKind::desktop, desktop_audio_.device_id);
    } catch (...) {
        exclude_own_sound_ = before;
        throw;
    }
}

// every item fills the canvas as far as its shape allows
void CaptureSources::fit_to_canvas()
{
    if (scene_) {
        obs_scene_enum_items(
            scene_.get(),
            [](obs_scene_t*, obs_sceneitem_t* item, void*) {
                fit_item_to_canvas(item);
                return true;
            },
            nullptr);
    }
}

// whether a monitor is captured
bool CaptureSources::has_video() const
{
    return video_ != nullptr;
}

// a copy, so the caller holds no lock
std::string CaptureSources::monitor() const
{
    const std::lock_guard lock{monitor_mutex_};
    return monitor_id_;
}

// read under the same lock as the id
bool CaptureSources::standing_in() const
{
    const std::lock_guard lock{monitor_mutex_};
    return standing_in_;
}

// libobs applies the new setting on its next video frame, as when OBS's own setting is changed
bool CaptureSources::select_monitor(const std::string& id)
{
    if (!video_) {
        throw std::logic_error{"there is no monitor capture to change"};
    }
    const std::lock_guard lock{monitor_mutex_};
    // any selection is the user's own choice, also of the monitor standing in
    standing_in_ = false;
    if (id == monitor_id_) {
        return false;
    }
    monitor_id_ = id;
    point_monitor();
    return true;
}

// what is added is shown before what goes is hidden, so no frame is left with neither
void CaptureSources::set_picture(const CapturedPicture& picture)
{
    const std::lock_guard lock{monitor_mutex_};
    if (picture == picture_) {
        return;
    }
    if (!video_) {
        throw std::logic_error{"there is no monitor capture to put a window in place of"};
    }
    const CapturedPicture before = std::exchange(picture_, picture);
    try {
        if (picture.window != before.window) {
            point_window();
        }
    } catch (...) {
        picture_ = before;
        throw;
    }
    point_monitor();
    if (picture.monitor) {
        obs_sceneitem_set_visible(monitor_item_, true);
    }
    if (window_item_ != nullptr) {
        obs_sceneitem_set_visible(window_item_, picture.window != 0);
    }
    if (!picture.monitor) {
        // a source that isn't shown lets go of what it captures
        obs_sceneitem_set_visible(monitor_item_, false);
    }
}

// libobs says 0 until the first picture has arrived, and while the window is minimized
bool CaptureSources::window_has_picture(platform::WindowHandle window) const
{
    const std::lock_guard lock{monitor_mutex_};
    return window != 0 && picture_.window == window && obs_source_get_width(window_.get()) > 0;
}

// the update takes effect before libobs draws its next frame, so the old monitor is never seen
void CaptureSources::point_monitor()
{
    const std::string& id = picture_.monitor_id.empty() ? monitor_id_ : picture_.monitor_id;
    if (id == pointed_monitor_id_) {
        return;
    }
    obs_data_t* data = obs_data_create();
    obs_data_set_string(data, "monitor_id", id.c_str());
    obs_source_update(video_.get(), data);
    obs_data_release(data);
    pointed_monitor_id_ = id;
}

// without a window the setting is empty, or libobs would look for another window like the last one.
// a new source is updated too: libobs looks for the window right after an update, but only a second
// after the source was created
void CaptureSources::point_window()
{
    if (!window_) {
        SourcePtr window = create_source("window_capture", "sentiment window", "window", "", "force_sdr");
        window_item_ = add_fitting_canvas(scene_.get(), window.get());
        window_ = std::move(window);
    }
    obs_data_t* data = obs_data_create();
    obs_data_set_string(data, "window", picture_.window != 0 ? window_setting(picture_.window).c_str() : "");
    obs_data_set_int(data, "method", kWindowsGraphicsCapture);
    obs_data_set_int(data, "priority", kMatchClass);
    obs_source_update(window_.get(), data);
    obs_data_release(data);
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/libobs_output.hpp"

#include "core/engine_error.hpp"
#include "obs/audio_extractor.hpp"
#include "obs/libobs_recording_output.hpp"
#include "obs/libobs_replay_output.hpp"
#include "platform/audio_devices.hpp"
#include "platform/monitors.hpp"
#include "platform/visible_app.hpp"

#include <obs.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace sentiment::obs {

// the sources are created first, so a missing monitor fails before any encoder exists
CapturePipeline::CapturePipeline(const ObsContext& context, const LibobsSettings& settings)
    : sources{context, settings.capture}
    , encoders{context, settings.encoder}
{
}

namespace {

// the pipeline's monitor capture, as the engine drives it
class LibobsMonitorCapture : public MonitorCapture {
public:
    // keeps the pipeline alive as long as it lives
    explicit LibobsMonitorCapture(std::shared_ptr<CapturePipeline> pipeline)
        : pipeline_{std::move(pipeline)}
    {
    }

    // what libobs can capture, described as Windows describes it
    std::vector<core::Monitor> monitors() const override
    {
        const std::vector<std::string> capturable = monitor_ids();
        const std::string captured = current();
        std::vector<core::Monitor> monitors;
        for (const platform::MonitorInfo& info : platform::list_monitors()) {
            if (std::find(capturable.begin(), capturable.end(), info.id) != capturable.end()) {
                monitors.push_back(core::Monitor{info.id, info.name, info.bounds.width, info.bounds.height,
                                                 info.primary, info.id == captured});
            }
        }
        return monitors;
    }

    // what the sources are pointed at
    std::string current() const override { return pipeline_->sources.monitor(); }

    // the sources know
    bool standing_in() const override { return pipeline_->sources.standing_in(); }

    // refuses what can't work before touching the capture
    bool select(const std::string& id) override
    {
        if (!pipeline_->sources.has_video()) {
            throw core::EngineError{core::EngineErrc::monitor_not_switchable,
                                    "the engine started with no monitor to capture; set monitor_id in the settings "
                                    "file and restart it"};
        }
        const std::vector<std::string> capturable = monitor_ids();
        if (std::find(capturable.begin(), capturable.end(), id) == capturable.end()) {
            throw core::EngineError{core::EngineErrc::unknown_monitor, "there is no such monitor to capture"};
        }
        return pipeline_->sources.select_monitor(id);
    }

private:
    std::shared_ptr<CapturePipeline> pipeline_;
};

// the pipeline's audio capture, as the engine drives it
class LibobsAudioCapture : public AudioCapture {
public:
    // keeps the pipeline alive as long as it lives
    explicit LibobsAudioCapture(std::shared_ptr<CapturePipeline> pipeline)
        : pipeline_{std::move(pipeline)}
    {
    }

    // what Windows lists, which are the devices libobs can open
    std::vector<core::AudioDevice> devices(core::AudioKind kind) const override
    {
        const std::string captured = current(kind);
        const auto direction = kind == core::AudioKind::desktop ? platform::AudioDirection::output
                                                                : platform::AudioDirection::input;
        std::vector<core::AudioDevice> devices;
        for (const platform::AudioDeviceInfo& info : platform::list_audio_devices(direction)) {
            devices.push_back(core::AudioDevice{info.id, info.name, info.is_default, info.id == captured});
        }
        return devices;
    }

    // what the sources are pointed at
    std::string current(core::AudioKind kind) const override { return pipeline_->sources.audio_device(kind); }

    // the sources know
    bool standing_in(core::AudioKind kind) const override { return pipeline_->sources.audio_standing_in(kind); }

    // refuses an id that isn't there before touching the capture
    bool select(core::AudioKind kind, const std::string& id) override
    {
        if (id != core::kDefaultAudioDevice && id != core::kNoAudioDevice) {
            const std::vector<core::AudioDevice> there = devices(kind);
            const auto has_id = [&id](const core::AudioDevice& device) { return device.id == id; };
            if (std::none_of(there.begin(), there.end(), has_id)) {
                throw core::EngineError{core::EngineErrc::unknown_audio_device, "there is no such audio device"};
            }
        }
        return pipeline_->sources.select_audio_device(kind, id);
    }

private:
    std::shared_ptr<CapturePipeline> pipeline_;
};

} // namespace

// releases the data object
void DataRelease::operator()(obs_data* data) const noexcept
{
    obs_data_release(data);
}

// the UTF-8 text of the path, which libobs reads whatever the system's code page is
std::string to_utf8(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return std::string{reinterpret_cast<const char*>(text.data()), text.size()};
}

LibobsOutputHandle::LibobsOutputHandle(std::shared_ptr<CapturePipeline> pipeline, const char* type, const char* name,
                                       obs_data* settings, std::function<void(int code)> on_stopped)
    : pipeline_{std::move(pipeline)}
    , name_{name}
    , on_stopped_{std::move(on_stopped)}
{
    output_ = obs_output_create(type, name, settings, nullptr);
    if (!output_) {
        throw std::runtime_error{"libobs can't create the " + name_ + " output"};
    }
    signal_handler_connect(obs_output_get_signal_handler(output_), "stop", &LibobsOutputHandle::on_stop_signal, this);
}

// no handler can run after this: the output owns the signal handler
LibobsOutputHandle::~LibobsOutputHandle()
{
    obs_output_release(output_);
}

// the encoders are set on every start, since stepping down replaces the video encoder. the mutex
// makes starting one output and changing the encoder for another take turns
std::optional<std::string> LibobsOutputHandle::start()
{
    const std::lock_guard lock{pipeline_->encoder_mutex};
    obs_output_set_video_encoder(output_, pipeline_->encoders.video());
    std::size_t track = 0;
    for (obs_encoder_t* encoder : pipeline_->encoders.audio()) {
        obs_output_set_audio_encoder(output_, encoder, track++);
    }
    if (obs_output_start(output_)) {
        // a file begins at a keyframe, and an encoder that another output already runs is up to 2 s
        // away from its next. asked on every start, also of the output that starts the encoder,
        // since AMD's encoder ignores the first update after it opens
        pipeline_->encoders.request_keyframe();
        return std::nullopt;
    }
    const char* error = obs_output_get_last_error(output_);
    return std::string{error && *error ? error : "libobs couldn't start the " + name_};
}

// the output lets go of the encoder first: the set may only replace one nothing uses
bool LibobsOutputHandle::use_fallback_encoder()
{
    const std::lock_guard lock{pipeline_->encoder_mutex};
    obs_output_set_video_encoder(output_, nullptr);
    return pipeline_->encoders.use_next_video_encoder();
}

// asks libobs to stop; the stop signal follows
void LibobsOutputHandle::stop()
{
    obs_output_stop(output_);
}

// the output of the handle
obs_output* LibobsOutputHandle::get() const
{
    return output_;
}

// libobs holds its lock for this signal, so it only reports the code
void LibobsOutputHandle::on_stop_signal(void* data, calldata_t* params)
{
    auto* self = static_cast<LibobsOutputHandle*>(data);
    self->on_stopped_(static_cast<int>(calldata_int(params, "code")));
}

// the outputs share one pipeline
OutputFactories make_libobs_output_factories(const ObsContext& context, const LibobsSettings& settings)
{
    auto pipeline = std::make_shared<CapturePipeline>(context, settings);
    OutputFactories factories;
    factories.monitors = std::make_shared<LibobsMonitorCapture>(pipeline);
    factories.audio = std::make_shared<LibobsAudioCapture>(pipeline);
    factories.visible_app = [pipeline] { return platform::visible_app_name(pipeline->sources.monitor()); };
    if (!pipeline->sources.has_video() && settings.capture.black_video_files == BlackVideoFiles::extract_audio) {
        factories.finish_file = [](const std::filesystem::path& file) { return replace_media_with_audio(file); };
    }
    factories.replay = [pipeline, settings](ReplayOutputEvents events) {
        return std::make_unique<LibobsReplayOutput>(pipeline, settings, std::move(events));
    };
    factories.recording = [pipeline](const std::filesystem::path& file, RecordingOutputEvents events) {
        return std::make_unique<LibobsRecordingOutput>(pipeline, file, std::move(events));
    };
    return factories;
}

} // namespace sentiment::obs

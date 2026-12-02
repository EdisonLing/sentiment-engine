// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/libobs_replay_output.hpp"

#include <obs.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace sentiment::obs {

namespace {

// releases the libobs data object
struct DataRelease {
    void operator()(obs_data_t* data) const noexcept { obs_data_release(data); }
};

// the replay_buffer output keeps this many seconds, and names clips like "2026-01-31 14-05-09.mp4"
// in the directory
obs_data_t* make_output_settings(const LibobsReplaySettings& settings)
{
    obs_data_t* data = obs_data_create();
    obs_data_set_string(data, "directory", settings.directory.generic_string().c_str());
    obs_data_set_string(data, "extension", "mp4");
    obs_data_set_int(data, "max_time_sec", settings.buffer_length.count());
    // 0 is no size limit: the length bounds the buffer, and libobs's default limit of 500 MB would
    // cut a long buffer short at a high bitrate
    obs_data_set_int(data, "max_size_mb", 0);
    return data;
}

} // namespace

// the sources are created first, so a missing monitor fails before any encoder exists
CapturePipeline::CapturePipeline(const ObsContext& context, const LibobsReplaySettings& settings)
    : sources{context, settings.capture}
    , encoders{context, settings.encoder}
{
}

LibobsReplayOutput::LibobsReplayOutput(std::shared_ptr<CapturePipeline> pipeline, const LibobsReplaySettings& settings,
                                       ReplayOutputEvents events)
    : pipeline_{std::move(pipeline)}
    , events_{std::move(events)}
{
    const std::unique_ptr<obs_data_t, DataRelease> output_settings{make_output_settings(settings)};
    output_ = obs_output_create("replay_buffer", "sentiment replay buffer", output_settings.get(), nullptr);
    if (!output_) {
        throw std::runtime_error{"libobs can't create the replay buffer output"};
    }

    signal_handler_t* signals = obs_output_get_signal_handler(output_);
    signal_handler_connect(signals, "stop", &LibobsReplayOutput::on_stop_signal, this);
    signal_handler_connect(signals, "saved", &LibobsReplayOutput::on_saved_signal, this);
}

// libobs joins its muxer thread while destroying the output, and that thread signals saved as its
// last act, so the handlers stay connected until the output is gone. none can run after that: the
// output owns the signal handler
LibobsReplayOutput::~LibobsReplayOutput()
{
    obs_output_release(output_);
}

// the encoders are set on every start, since stepping down replaces the video encoder
std::optional<std::string> LibobsReplayOutput::start()
{
    obs_output_set_video_encoder(output_, pipeline_->encoders.video());
    obs_output_set_audio_encoder(output_, pipeline_->encoders.audio(), 0);
    if (obs_output_start(output_)) {
        return std::nullopt;
    }
    const char* error = obs_output_get_last_error(output_);
    return std::string{error && *error ? error : "libobs couldn't start the replay buffer"};
}

// the output lets go of the encoder first: the set may only replace one nothing uses
bool LibobsReplayOutput::use_fallback_encoder()
{
    obs_output_set_video_encoder(output_, nullptr);
    return pipeline_->encoders.use_next_video_encoder();
}

// asks libobs to stop; the stop signal follows
void LibobsReplayOutput::stop()
{
    obs_output_stop(output_);
}

// asks the output to save; the saved signal follows
void LibobsReplayOutput::save()
{
    calldata_t params{};
    proc_handler_call(obs_output_get_proc_handler(output_), "save", &params);
    calldata_free(&params);
}

// libobs holds its lock for this signal, so it only reports the code
void LibobsReplayOutput::on_stop_signal(void* data, calldata_t* params)
{
    auto* self = static_cast<LibobsReplayOutput*>(data);
    self->events_.stopped(static_cast<int>(calldata_int(params, "code")));
}

// the clip's path is read from the output as libobs finishes writing it
void LibobsReplayOutput::on_saved_signal(void* data, calldata_t* /*params*/)
{
    auto* self = static_cast<LibobsReplayOutput*>(data);
    calldata_t result{};
    proc_handler_call(obs_output_get_proc_handler(self->output_), "get_last_replay", &result);
    const char* path = nullptr;
    calldata_get_string(&result, "path", &path);
    self->events_.saved(path ? std::filesystem::path{path} : std::filesystem::path{});
    calldata_free(&result);
}

// the factory shares one pipeline between the outputs it creates
ReplayOutputFactory make_libobs_replay_output_factory(const ObsContext& context, const LibobsReplaySettings& settings)
{
    auto pipeline = std::make_shared<CapturePipeline>(context, settings);
    return [pipeline, settings](ReplayOutputEvents events) {
        return std::make_unique<LibobsReplayOutput>(pipeline, settings, std::move(events));
    };
}

} // namespace sentiment::obs

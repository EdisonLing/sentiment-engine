// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/libobs_replay_output.hpp"

#include "obs/clip_name.hpp"
#include "obs/encoder_set.hpp"

#include <obs.h>

#include <utility>

namespace sentiment::obs {

namespace {

// the replay_buffer output keeps the pipeline's length of footage, and writes clips in its directory
DataPtr make_output_settings(CapturePipeline& pipeline)
{
    DataPtr data{obs_data_create()};
    obs_data_set_string(data.get(), "directory", to_utf8(pipeline.clip_directory).c_str());
    obs_data_set_string(data.get(), "extension", "mp4");
    // libobs drops footage up to the next keyframe once it has more than this, so without the extra
    // interval a clip could be that much shorter than the length asked for
    obs_data_set_int(data.get(), "max_time_sec", (pipeline.buffer_length() + kKeyframeInterval).count());
    // 0 is no size limit: the length bounds the buffer, and libobs's default limit of 500 MB would
    // cut a long buffer short at a high bitrate
    obs_data_set_int(data.get(), "max_size_mb", 0);
    return data;
}

} // namespace

LibobsReplayOutput::LibobsReplayOutput(const std::shared_ptr<CapturePipeline>& pipeline, ReplayOutputEvents events)
    : events_{std::move(events)}
    , handle_{pipeline, "replay_buffer", "sentiment replay buffer", make_output_settings(*pipeline).get(),
              [this](int code) { events_.stopped(code); }}
{
    signal_handler_connect(obs_output_get_signal_handler(handle_.get()), "saved", &LibobsReplayOutput::on_saved_signal,
                           this);
}

// the handle does it
std::optional<std::string> LibobsReplayOutput::start()
{
    return handle_.start();
}

// the handle does it
bool LibobsReplayOutput::use_fallback_encoder()
{
    return handle_.use_fallback_encoder();
}

// the handle does it
void LibobsReplayOutput::stop()
{
    handle_.stop();
}

// the handle does it
void LibobsReplayOutput::stop_at_once()
{
    handle_.stop_at_once();
}

// asks the output to save; the saved signal follows. libobs reads the name's format from the
// settings when it begins to write, which it does only after the save was asked for
void LibobsReplayOutput::save(const std::string& app_name)
{
    const DataPtr settings{obs_output_get_settings(handle_.get())};
    obs_data_set_string(settings.get(), "format", clip_name_format(app_name).c_str());
    calldata_t params{};
    proc_handler_call(obs_output_get_proc_handler(handle_.get()), "save", &params);
    calldata_free(&params);
}

// like the name's format, libobs reads the directory when it begins to write a clip
void LibobsReplayOutput::set_clip_directory(const std::filesystem::path& directory)
{
    const DataPtr settings{obs_output_get_settings(handle_.get())};
    obs_data_set_string(settings.get(), "directory", to_utf8(directory).c_str());
}

// the clip's path is read from the output as libobs finishes writing it
void LibobsReplayOutput::on_saved_signal(void* data, calldata_t* /*params*/)
{
    auto* self = static_cast<LibobsReplayOutput*>(data);
    calldata_t result{};
    proc_handler_call(obs_output_get_proc_handler(self->handle_.get()), "get_last_replay", &result);
    const char* path = nullptr;
    calldata_get_string(&result, "path", &path);
    std::filesystem::path clip =
        path ? std::filesystem::path{std::u8string{reinterpret_cast<const char8_t*>(path)}} : std::filesystem::path{};
    // libobs joins the folder and file name with forward slashes; clients get a Windows path
    clip.make_preferred();
    self->events_.saved(std::move(clip));
    calldata_free(&result);
}

} // namespace sentiment::obs

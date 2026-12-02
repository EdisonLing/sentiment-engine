// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/libobs_recording_output.hpp"

#include <obs.h>

#include <utility>

namespace sentiment::obs {

namespace {

// the mp4_output writes to the given file, and splits nothing and limits nothing by itself
DataPtr make_output_settings(const std::filesystem::path& file)
{
    DataPtr data{obs_data_create()};
    obs_data_set_string(data.get(), "path", to_utf8(file).c_str());
    return data;
}

} // namespace

LibobsRecordingOutput::LibobsRecordingOutput(std::shared_ptr<CapturePipeline> pipeline,
                                             const std::filesystem::path& file, RecordingOutputEvents events)
    : events_{std::move(events)}
    , handle_{std::move(pipeline), "mp4_output", "sentiment recording", make_output_settings(file).get(),
              [this](int code) { events_.stopped(code); }}
{
}

// the handle does it
std::optional<std::string> LibobsRecordingOutput::start()
{
    return handle_.start();
}

// the handle does it
bool LibobsRecordingOutput::use_fallback_encoder()
{
    return handle_.use_fallback_encoder();
}

// the handle does it
void LibobsRecordingOutput::stop()
{
    handle_.stop();
}

} // namespace sentiment::obs

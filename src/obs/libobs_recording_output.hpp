// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/libobs_output.hpp"

namespace sentiment::obs {

// a recording on libobs: its mp4_output, which writes a hybrid MP4 that survives a crash, fed by
// the pipeline's encoders
class LibobsRecordingOutput final : public RecordingOutput {
public:
    // creates the output for the file, not started yet, reporting to the events; throws
    // std::runtime_error if libobs can't create it
    LibobsRecordingOutput(std::shared_ptr<CapturePipeline> pipeline, const std::filesystem::path& file,
                          RecordingOutputEvents events);

    // destroys the output, which stops it if it still runs; the file is closed after that
    ~LibobsRecordingOutput() override = default;

    // gives the output the pipeline's encoders and starts it; returns libobs's reason on failure
    std::optional<std::string> start() override;

    // lets the output go of the video encoder and has the pipeline switch to the next one
    bool use_fallback_encoder() override;

    // asks libobs to stop the output
    void stop() override;

private:
    RecordingOutputEvents events_;
    // last member: it is destroyed first, and its output may still signal while that happens
    LibobsOutputHandle handle_;
};

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/libobs_output.hpp"

namespace sentiment::obs {

// the replay buffer on libobs: its replay_buffer output, fed by the pipeline's encoders
class LibobsReplayOutput final : public ReplayOutput {
public:
    // creates the output, not started yet, reporting to the events; throws std::runtime_error if
    // libobs can't create it
    LibobsReplayOutput(const std::shared_ptr<CapturePipeline>& pipeline, ReplayOutputEvents events);

    // destroys the output, which stops it if it still runs and finishes a clip being written. the
    // events keep arriving until it is gone, so that clip is reported
    ~LibobsReplayOutput() override = default;

    // gives the output the pipeline's encoders and starts it; returns libobs's reason on failure
    std::optional<std::string> start() override;

    // lets the output go of the video encoder and has the pipeline switch to the next one
    bool use_fallback_encoder() override;

    // asks libobs to stop the output
    void stop() override;

    // asks libobs to stop the output at the encoder's next packet
    void stop_at_once() override;

    // asks libobs to save a clip
    void save(const std::string& app_name) override;

    // clips whose writing begins from now on go in the directory
    void set_clip_directory(const std::filesystem::path& directory) override;

private:
    // the libobs saved signal; data is the output it belongs to
    static void on_saved_signal(void* data, calldata* params);

    ReplayOutputEvents events_;
    // last member: it is destroyed first, and its output may still signal while that happens
    LibobsOutputHandle handle_;
};

} // namespace sentiment::obs

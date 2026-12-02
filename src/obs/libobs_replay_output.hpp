// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/capture_sources.hpp"
#include "obs/encoder_set.hpp"
#include "obs/replay_output.hpp"

#include <chrono>
#include <filesystem>
#include <memory>

struct obs_output;
struct calldata;

namespace sentiment::obs {

class ObsContext;

// what the replay buffer captures, encodes and keeps
struct LibobsReplaySettings {
    CaptureSettings capture;
    EncoderSettings encoder;
    // where clips are written; created when the first one is saved
    std::filesystem::path directory;
    // how much footage the buffer keeps, and so how long a clip can be
    std::chrono::seconds buffer_length{30};
};

// the sources and encoders every output of the engine shares, so the screen is captured and
// encoded once however many outputs run. outputs must be destroyed before it
struct CapturePipeline {
    // captures and encodes with the settings; throws what CaptureSources and EncoderSet throw
    CapturePipeline(const ObsContext& context, const LibobsReplaySettings& settings);

    CaptureSources sources;
    EncoderSet encoders;
};

// the replay buffer on libobs: its replay_buffer output, fed by the pipeline's encoders
class LibobsReplayOutput final : public ReplayOutput {
public:
    // creates the output, not started yet, reporting to the events; throws std::runtime_error if
    // libobs can't create it. keeps the pipeline alive as long as it lives
    LibobsReplayOutput(std::shared_ptr<CapturePipeline> pipeline, const LibobsReplaySettings& settings,
                       ReplayOutputEvents events);

    // destroys the output, which stops it if it still runs and finishes a clip being written. the
    // events keep arriving until it is gone, so that clip is reported
    ~LibobsReplayOutput() override;

    // gives the output the pipeline's encoders and starts it; returns libobs's reason on failure
    std::optional<std::string> start() override;

    // lets the output go of the video encoder and has the pipeline switch to the next one
    bool use_fallback_encoder() override;

    // asks libobs to stop the output
    void stop() override;

    // asks libobs to save a clip
    void save() override;

private:
    // the libobs stop signal; data is the output it belongs to
    static void on_stop_signal(void* data, calldata* params);

    // the libobs saved signal; data is the output it belongs to
    static void on_saved_signal(void* data, calldata* params);

    std::shared_ptr<CapturePipeline> pipeline_;
    ReplayOutputEvents events_;
    // released by hand in the destructor: signal handlers use it until the output is destroyed
    obs_output* output_ = nullptr;
};

// creates the capture pipeline, and returns the factory that makes the engine's replay outputs
// from it. throws what CapturePipeline throws, e.g. when the monitor is missing and that is not
// allowed
ReplayOutputFactory make_libobs_replay_output_factory(const ObsContext& context, const LibobsReplaySettings& settings);

} // namespace sentiment::obs

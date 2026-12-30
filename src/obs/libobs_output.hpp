// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/capture_sources.hpp"
#include "obs/encoder_set.hpp"
#include "obs/obs_context.hpp"
#include "obs/output.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

struct obs_output;
struct obs_data;
struct calldata;

namespace sentiment::obs {

// what libobs captures, encodes and keeps for the engine's outputs
struct LibobsSettings {
    CaptureSettings capture;
    EncoderSettings encoder;
    // where replay clips are written; created when the first one is saved
    std::filesystem::path clip_directory;
    // how much footage the replay buffer keeps, and so how long a clip can be
    std::chrono::seconds buffer_length{30};
};

// the sources and encoders every output of the engine shares, so the screen is captured and
// encoded once however many outputs run. outputs must be destroyed before it
struct CapturePipeline {
    // captures and encodes with the settings; the context must outlive this. throws what
    // CaptureSources and EncoderSet throw
    CapturePipeline(ObsContext& context, const LibobsSettings& settings);

    // changes the picture, the encoders and the length of the replay buffer, and only what differs.
    // no output may exist. throws std::runtime_error if libobs can't, after putting back what was
    // there before
    void reconfigure(const VideoSettings& video, const LibobsSettings& settings);

    // changes the video bitrate, also while outputs run
    void set_video_bitrate(std::uint32_t kbps);

    // how much footage a replay output created from now on keeps
    std::chrono::seconds buffer_length();

    // sets the picture up
    ObsContext& obs_context;
    // where replay outputs write their clips until they are told otherwise
    const std::filesystem::path clip_directory;
    CaptureSources sources;
    // never empty while an output exists; replaced as a whole by reconfigure
    std::unique_ptr<EncoderSet> encoders;
    // held while an output takes the encoders or they are changed, so the two never overlap. guards
    // the buffer length too
    std::mutex encoder_mutex;

private:
    std::chrono::seconds buffer_length_;
};

// releases a libobs data object
struct DataRelease {
    void operator()(obs_data* data) const noexcept;
};
using DataPtr = std::unique_ptr<obs_data, DataRelease>;

// a path as the UTF-8 text libobs expects, whatever the system's code page is
std::string to_utf8(const std::filesystem::path& path);

// a libobs output of any type, and what the engine does with every one of them: give it the
// pipeline's encoders, start it, step the encoder down, and stop it. its stop signal is reported
// to the callback
class LibobsOutputHandle {
public:
    // creates the output of the libobs type with the settings, not started yet; throws
    // std::runtime_error if libobs can't create it. on_stopped is called from libobs's threads
    // with the stop code, so it only records and posts. keeps the pipeline alive as long as it lives
    LibobsOutputHandle(std::shared_ptr<CapturePipeline> pipeline, const char* type, const char* name,
                       obs_data* settings, std::function<void(int code)> on_stopped);

    // destroys the output, which stops it if it still runs. libobs joins the threads of a muxer
    // while doing that, and they may still signal, so the output's own handlers stay connected
    // until it is gone
    ~LibobsOutputHandle();

    LibobsOutputHandle(const LibobsOutputHandle&) = delete;
    LibobsOutputHandle& operator=(const LibobsOutputHandle&) = delete;

    // gives the output the pipeline's encoders and starts it, with a keyframe as soon as the encoder
    // can make one; returns libobs's reason on failure
    std::optional<std::string> start();

    // lets the output go of the video encoder and has the pipeline switch to the next one
    bool use_fallback_encoder();

    // asks libobs to stop the output
    void stop();

    // asks libobs to stop the output at the encoder's next packet, whatever moment that is of
    void stop_at_once();

    // the libobs output, for the signals and procedures of its own type
    obs_output* get() const;

private:
    // the libobs stop signal; data is the handle it belongs to
    static void on_stop_signal(void* data, calldata* params);

    std::shared_ptr<CapturePipeline> pipeline_;
    std::string name_;
    std::function<void(int code)> on_stopped_;
    // released by hand in the destructor: signal handlers use it until the output is destroyed
    obs_output* output_ = nullptr;
};

// creates the capture pipeline, and returns the factories that make the engine's outputs from it.
// throws what CapturePipeline throws, e.g. when the monitor is missing and that is not allowed
OutputFactories make_libobs_output_factories(ObsContext& context, const LibobsSettings& settings);

// the factories on a pipeline the caller keeps, to change it while the engine runs. the files of
// black video are treated as the settings say
OutputFactories make_libobs_output_factories(std::shared_ptr<CapturePipeline> pipeline, BlackVideoFiles black_video_files);

} // namespace sentiment::obs

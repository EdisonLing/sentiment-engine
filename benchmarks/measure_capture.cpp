// SPDX-License-Identifier: GPL-2.0-or-later

#include "measure_capture.hpp"

#include "encoder_usage.hpp"

#include "core/engine_listener.hpp"
#include "obs/libobs_output.hpp"
#include "obs/obs_context.hpp"
#include "obs/obs_engine.hpp"
#include "platform/process.hpp"

#include <obs.h>

#include <windows.h>

#include <psapi.h>

#include <condition_variable>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>

namespace sentiment::benchmark {

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

// how long the capture and the encoder get to come up to speed before anything counts
constexpr std::chrono::seconds kWarmUp = 3s;
// measured for this much longer than the buffer is long, so it is full when a clip is saved
constexpr std::chrono::seconds kPastFull = 5s;
constexpr int kSaves = 3;
// the engine gives a save up before this
constexpr std::chrono::seconds kSaveTimeout = 15s;

// waits for the outcome of one clip save at a time
class SaveListener : public core::EngineListener {
public:
    // the clip was written
    void on_clip_saved(const core::ClipInfo& clip) override { finish(clip.path); }

    // there is no clip
    void on_clip_save_failed(core::SaveFailure /*failure*/) override { finish(std::nullopt); }

    // the clip of the save that was asked for last; empty if it failed
    std::optional<std::filesystem::path> wait()
    {
        std::unique_lock lock{mutex_};
        ended_.wait_for(lock, kSaveTimeout, [this] { return done_; });
        done_ = false;
        return std::exchange(clip_, std::nullopt);
    }

private:
    // keeps the outcome
    void finish(std::optional<std::filesystem::path> clip)
    {
        {
            const std::lock_guard lock{mutex_};
            clip_ = std::move(clip);
            done_ = true;
        }
        ended_.notify_all();
    }

    std::mutex mutex_;
    std::condition_variable ended_;
    bool done_ = false;
    std::optional<std::filesystem::path> clip_;
};

// the processor time this process has used
std::chrono::duration<double> processor_time()
{
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    ::GetProcessTimes(::GetCurrentProcess(), &created, &exited, &kernel, &user);
    // Windows counts in 100 ns
    const auto ticks = [](const FILETIME& time) {
        return static_cast<double>(std::uint64_t{time.dwHighDateTime} << 32 | time.dwLowDateTime);
    };
    return std::chrono::duration<double>{(ticks(kernel) + ticks(user)) / 1e7};
}

// the memory this process has asked for, whether or not Windows keeps it in RAM
std::uint64_t memory_in_use()
{
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    ::GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                           sizeof(counters));
    return counters.PrivateUsage;
}

// libobs's frame counts, which only go up
struct FrameCounts {
    std::uint32_t drawn = ::obs_get_total_frames();
    std::uint32_t late = ::obs_get_lagged_frames();
    std::uint32_t encoded = ::video_output_get_total_frames(::obs_get_video());
    std::uint32_t skipped = ::video_output_get_skipped_frames(::obs_get_video());
};

// lets the armed engine record until its buffer is full, and notes what that costs
void measure_recording(Measurement& measurement, std::chrono::seconds buffer)
{
    std::this_thread::sleep_for(kWarmUp);
    EncoderUsage encoder{platform::current_process_id()};
    const FrameCounts before;
    const auto processor_before = processor_time();
    const Clock::time_point start = Clock::now();
    double load_sum = 0;
    int loads = 0;
    while (Clock::now() - start < buffer + kPastFull) {
        std::this_thread::sleep_for(1s);
        if (const std::optional<double> load = encoder.read()) {
            load_sum += *load;
            ++loads;
        }
    }
    const std::chrono::duration<double> elapsed = Clock::now() - start;
    measurement.processor = (processor_time() - processor_before) / elapsed * 100;
    const FrameCounts after;
    measurement.drawn = after.drawn - before.drawn;
    measurement.late = after.late - before.late;
    measurement.encoded = after.encoded - before.encoded;
    measurement.skipped = after.skipped - before.skipped;
    if (loads > 0) {
        measurement.encoder_load = load_sum / loads;
    }
    measurement.memory_bytes = memory_in_use();
}

// saves a few clips of the full buffer, one after another
void measure_saves(Measurement& measurement, obs::ObsEngine& engine, SaveListener& listener)
{
    for (int i = 0; i < kSaves; ++i) {
        const Clock::time_point asked = Clock::now();
        engine.save_clip();
        const std::optional<std::filesystem::path> clip = listener.wait();
        if (!clip) {
            ++measurement.failed_saves;
            continue;
        }
        measurement.saves.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - asked));
        std::error_code ignored;
        measurement.clip_bytes = std::filesystem::file_size(*clip, ignored);
        std::filesystem::remove(*clip, ignored);
    }
}

} // namespace

// with time for libobs to start and stop
std::chrono::seconds longest_measurement(std::chrono::seconds buffer)
{
    return kWarmUp + buffer + kPastFull + kSaves * kSaveTimeout + 60s;
}

// no sound is captured, as it may be private and costs next to nothing
Measurement measure_capture(const Picture& picture, const MeasureSettings& settings)
{
    Measurement measurement;
    measurement.picture = picture;
    try {
        obs::ObsContext context{obs::VideoSettings{picture.width, picture.height, picture.fps}};
        obs::LibobsSettings libobs;
        libobs.capture.monitor_id = settings.monitor_id;
        libobs.capture.desktop_audio_device_id = core::kNoAudioDevice;
        libobs.capture.microphone_device_id = core::kNoAudioDevice;
        libobs.encoder.video_bitrate_kbps = bitrate_for(picture);
        libobs.clip_directory = settings.clip_directory;
        libobs.buffer_length = settings.buffer;
        const auto pipeline = std::make_shared<obs::CapturePipeline>(context, libobs);
        SaveListener listener;
        obs::ObsEngine engine{
            obs::make_libobs_output_factories(pipeline, libobs.capture.black_video_files),
            obs::ObsEngineSettings{.clip_directory = settings.clip_directory},
        };
        engine.set_listener(&listener);
        engine.arm_buffer();
        measurement.encoder = pipeline->encoders->video_encoder_id();
        measure_recording(measurement, settings.buffer);
        measure_saves(measurement, engine, listener);
    } catch (const std::exception& error) {
        measurement.failure = error.what();
    }
    return measurement;
}

} // namespace sentiment::benchmark

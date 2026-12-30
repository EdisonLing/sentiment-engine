// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/obs_engine.hpp"
#include "obs/output.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace sentiment::test {

// what every stand-in output does: nothing but record what the engine asked of it, and follow the
// script the test sets. shared between the test and the outputs its factory creates
struct FakeOutputControl {
    virtual ~FakeOutputControl() = default;

    // how many starts fail before one succeeds, and how many step-downs are left to offer
    std::atomic<int> failing_starts = 0;
    std::atomic<int> fallbacks = 0;
    // when set, stop() and save() do nothing: libobs stalls, and the engine's timers must end it
    std::atomic<bool> stall = false;
    // whether stop() reports right away (unless stalled); a test that wants to report later turns
    // it off and calls report_stopped itself
    std::atomic<bool> answer_stop = true;
    // how long destroying an output takes (libobs joins threads and flushes files)
    std::atomic<int> destroy_delay_ms = 0;
    // how many outputs existed when the newest one was created
    std::atomic<int> alive_at_last_create = 0;
    // how many outputs exist, and how many were created and asked to start, step down and stop
    std::atomic<int> alive = 0;
    std::atomic<int> created = 0;
    std::atomic<int> starts = 0;
    std::atomic<int> step_downs = 0;
    std::atomic<int> stops = 0;
    // how many frames the video encoder gets through each time its counts are read, at most what is
    // left. 240 are due each time, which is a second of them
    std::atomic<int> frames_encoded = 240;
    // how many of the 240 are drawn late
    std::atomic<int> frames_late = 0;
    // how often the counts were read, and how many lines were logged
    std::atomic<int> count_reads = 0;
    std::atomic<int> lines_logged = 0;

    // reports a stop as libobs would, from the calling thread. libobs can't report from an output
    // that is gone, so that fails the test
    virtual void report_stopped(int code) = 0;
};

// the script of the replay buffer stand-in
struct FakeReplayControl : FakeOutputControl {
    // what libobs does with a clip being written when the output is destroyed: it finishes it and
    // reports it as its last act (the muxer thread is joined), or the clip was never started and
    // nothing is reported
    std::atomic<bool> finish_save_on_destroy = false;
    // whether save() reports right away (unless stalled); a test that wants to report later turns
    // it off and calls report_saved itself
    std::atomic<bool> answer_save = true;
    // when set, stop() does nothing but stop_at_once() works: the encoder is so far behind that it
    // doesn't reach the moment of a stop
    std::atomic<bool> encoder_never_catches_up = false;
    // how many of the stops were asked for with stop_at_once()
    std::atomic<int> stops_at_once = 0;
    // how many saves were asked for
    std::atomic<int> saves = 0;

    // the app the last save was named after, the clip folder below, and the events of the newest output
    std::mutex mutex;
    std::string last_app;
    // where the newest output was last told to save clips
    std::filesystem::path clip_directory;
    std::optional<sentiment::obs::ReplayOutputEvents> events;

    // reports a stop of the newest output
    void report_stopped(int code) override;

    // reports a saved clip the same way
    void report_saved(const std::filesystem::path& path);
};

// the script of the recording stand-in
struct FakeRecordingControl : FakeOutputControl {
    // the file the newest output was asked to write, and its events
    std::mutex mutex;
    std::filesystem::path last_path;
    std::optional<sentiment::obs::RecordingOutputEvents> events;

    // reports a stop of the newest output
    void report_stopped(int code) override;
};

// the factories the engine starts outputs with; a null control leaves that output unavailable.
// the first control given also scripts the encoder's frame counts, which go on at each read
sentiment::obs::OutputFactories make_fake_output_factories(std::shared_ptr<FakeReplayControl> replay,
                                                           std::shared_ptr<FakeRecordingControl> recording = nullptr);

} // namespace sentiment::test

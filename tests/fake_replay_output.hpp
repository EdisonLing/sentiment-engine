// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/replay_output.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>

namespace sentiment::test {

// a replay output that does nothing but record what the engine asked of it, and lets the test say
// what libobs would report. shared between the test and the outputs its factory creates
struct FakeReplayControl {
    // how many starts fail before one succeeds, and how many step-downs are left to offer
    std::atomic<int> failing_starts = 0;
    std::atomic<int> fallbacks = 0;
    // when set, stop() and save() do nothing: libobs stalls, and the engine's timers must end it
    std::atomic<bool> stall = false;
    // what libobs does with a clip being written when the output is destroyed: it finishes it and
    // reports it as its last act (the muxer thread is joined), or the clip was never started and
    // nothing is reported
    std::atomic<bool> finish_save_on_destroy = false;
    // whether stop() and save() report right away (unless stalled); a test that wants to report
    // later turns them off and calls report_stopped or report_saved itself
    std::atomic<bool> answer_stop = true;
    std::atomic<bool> answer_save = true;
    // how long destroying an output takes (libobs joins threads and flushes files)
    std::atomic<int> destroy_delay_ms = 0;
    // how many outputs existed when the newest one was created
    std::atomic<int> alive_at_last_create = 0;
    // how many outputs exist, and how many were created and asked to start, step down, stop and save
    std::atomic<int> alive = 0;
    std::atomic<int> created = 0;
    std::atomic<int> starts = 0;
    std::atomic<int> step_downs = 0;
    std::atomic<int> stops = 0;
    std::atomic<int> saves = 0;

    // the events of the newest output
    std::mutex mutex;
    std::optional<sentiment::obs::ReplayOutputEvents> events;

    // reports a stop as libobs would, from the calling thread. libobs can't report from an output
    // that is gone, so that fails the test
    void report_stopped(int code);

    // reports a saved clip the same way
    void report_saved(const std::filesystem::path& path);
};

// the factory the engine arms outputs with
sentiment::obs::ReplayOutputFactory make_fake_replay_output_factory(std::shared_ptr<FakeReplayControl> control);

} // namespace sentiment::test

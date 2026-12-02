// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine.hpp"
#include "obs/clip_save_lifecycle.hpp"
#include "obs/event_thread.hpp"
#include "obs/output_lifecycle.hpp"
#include "obs/replay_output.hpp"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>

namespace sentiment::obs {

// how long the engine waits before giving up on libobs
struct ObsEngineSettings {
    // a requested stop that hasn't finished by then is reported as stopped (reason unknown)
    std::chrono::milliseconds stop_timeout{10000};
    // a clip save that hasn't finished by then is abandoned and reported as timed out
    std::chrono::milliseconds save_timeout{10000};
};

// the engine interface on libobs: the rules for arming the replay buffer and saving clips (see
// OutputLifecycle and ClipSaveLifecycle), and the listener events they end in. the outputs
// themselves come from the factory, so these rules don't depend on libobs
class ObsEngine : public core::Engine {
public:
    // uses the factory for every replay output it arms
    explicit ObsEngine(ReplayOutputFactory factory, const ObsEngineSettings& settings = {});

    // stops the replay buffer and waits, up to the stop timeout, for it and a clip save in progress
    ~ObsEngine() override;

    // starts the replay output and waits for a stop in progress first; see core::Engine
    void arm_buffer() override;

    // asks the replay output to stop; it ends with on_buffer_stopped
    void disarm_buffer() override;

    // asks the replay output to save a clip; it ends with on_clip_saved or on_clip_save_failed
    void save_clip() override;

    // not supported yet: always throws start_failed
    core::RecordingInfo start_recording() override;

    // nothing can be recording yet: always throws not_recording
    void stop_recording() override;

    // the replay buffer's state and whether a save is running
    core::EngineStatus status() const override;

    // replaces the listener, once no callback to the old one is running
    void set_listener(core::EngineListener* listener) override;

private:
    // the stopped event of the output of that run, on the event thread
    void on_output_stopped(std::uint64_t generation, int code);

    // the saved event of the output, on the event thread
    void on_output_saved(const std::filesystem::path& path);

    // the stop timer ran out, on the event thread
    void on_stop_timeout();

    // under the lock: takes the output out of the engine, to be retired. libobs finishes a clip
    // being written while it destroys the output, so the output goes only after a stop
    std::unique_ptr<ReplayOutput> take_output();

    // destroys an output taken out (without the lock), then posts on_output_gone behind the
    // events that destroying it produced
    void retire(std::unique_ptr<ReplayOutput> output);

    // an output is destroyed and every event it produced has been handled, on the event thread: a
    // save that is still waiting can't finish any more, so it ends as failed
    void on_output_gone();

    // the save timer ran out, on the event thread
    void on_save_timeout();

    // reports that the replay buffer stopped, once the output is gone
    void report_buffer_stopped(core::StopReason reason);

    // runs fn on the listener, if there is one, holding the lock that set_listener waits on
    template <typename Fn>
    void notify(Fn&& fn);

    ReplayOutputFactory factory_;
    ObsEngineSettings settings_;

    // guards the lifecycles, the output and the timers; libobs is never called with it held when
    // the call may block (starting), and signals never take it (they post to the event thread)
    mutable std::mutex mutex_;
    // signals that the replay buffer has stopped or a clip save ended
    std::condition_variable changed_;
    OutputLifecycle buffer_;
    ClipSaveLifecycle save_;
    std::unique_ptr<ReplayOutput> output_;
    // outputs taken out and not yet gone; arming waits for them, so a new output never starts
    // while the old one still holds the encoders
    int retiring_ = 0;
    std::optional<EventThread::TimerId> stop_timer_;
    std::optional<EventThread::TimerId> save_timer_;

    // held while a callback runs, so replacing the listener waits for it
    std::mutex listener_mutex_;
    core::EngineListener* listener_ = nullptr;

    // last member: its tasks use the others, so it is destroyed (and drained) first
    EventThread events_;
};

} // namespace sentiment::obs

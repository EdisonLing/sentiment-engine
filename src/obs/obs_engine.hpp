// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine.hpp"
#include "obs/clip_save_lifecycle.hpp"
#include "obs/encoder_load.hpp"
#include "obs/event_thread.hpp"
#include "obs/file_finisher.hpp"
#include "obs/output.hpp"
#include "obs/output_lifecycle.hpp"
#include "obs/output_reaper.hpp"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace sentiment::obs {

// how the engine behaves around libobs
struct ObsEngineSettings {
    // a requested stop that hasn't finished by then is reported as stopped (reason timed_out)
    std::chrono::milliseconds stop_timeout{10000};
    // a clip save that hasn't finished by then is abandoned and reported as timed out. the time starts
    // once the encoder has reached the moment of the save, as libobs can't write the clip before
    std::chrono::milliseconds save_timeout{10000};
    // the longest that a save may take with that. no other clip can be saved meanwhile. a busy PC was
    // seen to delay the encoder by 17 seconds
    std::chrono::milliseconds longest_save{60000};
    // an output that isn't destroyed by then (libobs is stuck closing it) no longer holds up the
    // report of a recording stop, which goes out as timed_out, and a start that was waiting for it
    // fails. the engine's destructor can't give up: it frees what the output still uses
    std::chrono::milliseconds destroy_timeout{10000};
    // where recordings are written; recording can't start while it is empty
    std::filesystem::path recordings_directory;
    // where the replay output writes clips, for listing them; none are listed while it is empty
    std::filesystem::path clip_directory;
    // how often the video encoder's frame counts are checked while an output runs (see EncoderLoad)
    std::chrono::milliseconds encoder_check_interval{1000};
};

// how many checks of the encoder are logged each time it is started, so a PC that is always busy doesn't
// fill the log
inline constexpr int kEncoderChecksToLog = 120;

// the engine interface on libobs: the rules for the replay buffer, clip saves and recordings (see
// OutputLifecycle and ClipSaveLifecycle), and the listener events they end in. the outputs
// themselves come from the factories, so these rules don't depend on libobs
class ObsEngine : public core::Engine {
public:
    // uses the factories for every output it starts
    explicit ObsEngine(OutputFactories factories, const ObsEngineSettings& settings = {});

    // stops both outputs and waits, up to the stop timeout, for them and a clip save in progress,
    // then until both are destroyed and every event they produced has been reported (which waits
    // as long as libobs takes to destroy them)
    ~ObsEngine() override;

    // starts the replay output and waits for a stop in progress first; see core::Engine
    void arm_buffer() override;

    // asks the replay output to stop; it ends with on_buffer_stopped
    void disarm_buffer() override;

    // asks the replay output to save a clip; it ends with on_clip_saved or on_clip_save_failed
    void save_clip() override;

    // what is in the clip folder now, whoever put it there
    core::ClipPage clips(std::size_t limit, std::size_t offset) const override;

    // starts the recording output on a new file and waits for a stop in progress first
    core::RecordingInfo start_recording() override;

    // asks the recording output to stop; it ends with on_recording_stopped
    void stop_recording() override;

    // what the capture lists
    std::vector<core::Monitor> monitors() const override;

    // switches the capture and reports it; see core::Engine
    void select_monitor(const std::string& id) override;

    // asks the window capture; see core::Engine
    void set_capture_target(const std::optional<core::CaptureTarget>& target) override;

    // asks the audio capture; without one there is nothing to list
    std::vector<core::AudioDevice> audio_devices(core::AudioKind kind) const override;

    // switches the device and reports it
    void select_audio_device(core::AudioKind kind, const std::string& id) override;

    // makes a change that no output may run during. the replay buffer is stopped for it, once a clip
    // being saved is finished, and armed again with an empty buffer; nothing can start meanwhile.
    // a recording is never stopped for it: while one runs the change isn't made. blocks until it is
    // over, so never call it from a listener callback. what the change throws is in the result
    core::BufferRestart reconfigure(const std::function<void()>& change);

    // saves clips in this directory from now on, and lists them from there; the footage is kept
    void set_clip_directory(const std::filesystem::path& directory);

    // writes the next recordings in this directory; one that is running stays where it is
    void set_recordings_directory(const std::filesystem::path& directory);

    // both outputs' state, whether a save is running and the captured monitor
    core::EngineStatus status() const override;

    // replaces the listener, once no callback to the old one is running
    void set_listener(core::EngineListener* listener) override;

private:
    // whether nothing may be recorded. takes the lock
    bool in_standby() const;

    // captures nothing and stops both outputs; the target lock must be held
    void enter_standby();

    // allows outputs again and arms the buffer if it is wanted, once the capture shows something; the
    // target lock must be held
    void end_standby();

    // reports what is captured in place of the monitor now, from the event thread
    void report_target();

    // one output and the bookkeeping around it. the lifecycle reports a start in progress as
    // stopped, so the engine keeps its own flag for it
    template <typename OutputT>
    struct Slot {
        OutputLifecycle lifecycle;
        std::unique_ptr<OutputT> output;
        bool starting = false;
        // taken out and not yet gone; starting waits for them, so a new output never starts while
        // the old one still holds the encoders
        int retiring = 0;
        std::optional<EventThread::TimerId> stop_timer;
    };

    // waits until the slot may start (no stop or retiring output in the way) and reserves it. the
    // lock is held on return
    template <typename OutputT>
    OutputLifecycle::StartResult reserve_start(Slot<OutputT>& slot, std::unique_lock<std::mutex>& lock);

    // creates and starts an output, without the lock, stepping down to the next encoder after a
    // failed start while the other output isn't using the encoders. returns why it failed
    template <typename OutputT, typename Make>
    std::optional<std::string> start_output(Slot<OutputT>& slot, std::unique_ptr<OutputT>& output, Make make);

    // under the lock: settles a start that ended with failure or not. keeps the output on success
    // and returns nothing; otherwise returns the reason the start failed, leaving the output, counted
    // as retiring, for the caller to retire
    template <typename OutputT>
    std::optional<std::string> settle_start(Slot<OutputT>& slot, std::unique_ptr<OutputT>& output,
                                            std::optional<std::string> failure, const char* name);

    // under the lock: asks the output to stop and arms its stop timer. false if it isn't active
    template <typename OutputT>
    bool begin_stop(Slot<OutputT>& slot, void (ObsEngine::*on_timeout)());

    // under the lock: asks the buffer to stop at once, or once the encoder has got there if a clip is
    // being saved
    void ask_to_stop(ReplayOutput& output);

    // asks a recording to stop once the encoder has got there
    static void ask_to_stop(RecordingOutput& output);

    // under the lock: takes the output out of the slot, to be retired. libobs finishes a clip being
    // written while it destroys the output, so an output goes only after a stop
    template <typename OutputT>
    std::unique_ptr<OutputT> take_output(Slot<OutputT>& slot);

    // a recording stop report that goes out once, either when the output is destroyed or when the
    // destroy timeout runs out. only used on the event thread
    struct PendingReport {
        std::function<void(core::StopReason, const std::filesystem::path&)> send;
        core::StopReason reason = core::StopReason::unknown;
        EventThread::TimerId timer = 0;
        bool sent = false;

        // sends the report with the reason and file, unless it already went out
        void fire(core::StopReason with, const std::filesystem::path& file)
        {
            if (!sent) {
                sent = true;
                send(with, file);
            }
        }
    };

    // what the file work after a clip or recording leaves: the file to report, and a clip's length
    struct FinishedFile {
        std::filesystem::path file;
        std::chrono::milliseconds duration{0};
    };

    // runs work on the finisher thread (given the file; it may throw, which reports the file as it
    // is), then done on the event thread
    void finish_file_later(const std::filesystem::path& file, std::function<FinishedFile(const std::filesystem::path&)> work,
                           std::function<void(const FinishedFile&)> done);

    // hands an output taken out (without the lock) to the reaper. once it is destroyed, the event
    // thread runs then (if any), and the gone handler, behind the events that destroying the
    // output produced
    template <typename OutputT>
    void retire(std::unique_ptr<OutputT> output, void (ObsEngine::*on_gone)(), std::function<void()> then = {});

    // whether the slot has an output starting, running, stopping or being destroyed
    template <typename OutputT>
    static bool busy(const Slot<OutputT>& slot);

    // whether the other slot than this one is idle, so the shared encoders may be changed. takes
    // the lock
    template <typename OutputT>
    bool other_output_idle(const Slot<OutputT>& slot) const;

    // under the lock, once an output has started: starts checking the encoder's frame counts, or has
    // them counted anew if that is being done already but the encoder had stopped in between
    void watch_encoder();

    // checks the counts, reports a change and sets the next check while an output runs, on the event
    // thread
    void on_encoder_check();

    // the stopped event of the replay output of that run, on the event thread
    void on_buffer_output_stopped(std::uint64_t generation, int code);

    // under the lock, after a check of the encoder: gives a clip being saved more time if the encoder
    // is still on its way to the moment of the save
    void wait_for_late_clip();

    // under the lock: from now on the save in progress gets the save timeout at most, as something
    // waits for it
    void hurry_save();

    // the saved event of the replay output, on the event thread
    void on_output_saved(const std::filesystem::path& path);

    // the replay output's stop timer ran out, on the event thread
    void on_buffer_stop_timeout();

    // the replay output is destroyed and every event it produced has been handled, on the event
    // thread: a save that is still waiting can't finish any more, so it ends as failed
    void on_buffer_output_gone();

    // the save timer ran out, on the event thread
    void on_save_timeout();

    // the stopped event of the recording output of that run, on the event thread
    void on_recording_output_stopped(std::uint64_t generation, int code);

    // the recording output's stop timer ran out, on the event thread
    void on_recording_stop_timeout();

    // the recording output is destroyed, on the event thread
    void on_recording_output_gone();

    // runs fn on the listener, if there is one, holding the lock that set_listener waits on
    template <typename Fn>
    void notify(Fn&& fn);

    OutputFactories factories_;
    ObsEngineSettings settings_;

    // held while what is captured is changed, so standby begins and ends as a whole. taken before mutex_
    std::mutex target_mutex_;

    // guards the settings, the slots, the save lifecycle and the timers; libobs is never called with it held
    // when the call may block (starting), and signals never take it (they post to the event thread)
    mutable std::mutex mutex_;
    // signals that an output started, stopped or was destroyed, a clip save ended, or a change was made
    std::condition_variable changed_;
    Slot<ReplayOutput> buffer_;
    Slot<RecordingOutput> recording_;
    // a change is being made that no output may run during; starting waits for it
    bool changing_ = false;
    // nothing may start, and whether the buffer is armed when that ends
    bool standby_ = false;
    bool buffer_waiting_ = false;
    ClipSaveLifecycle save_;
    std::optional<EventThread::TimerId> save_timer_;
    // when the save in progress was asked for, and when it is abandoned whatever the encoder does
    Clock::time_point save_begun_;
    Clock::time_point save_limit_;
    // the engine is going away and has waited long enough for the clip
    bool drop_save_ = false;
    EncoderLoad encoder_load_;
    // whether a check of the encoder is set
    bool watching_encoder_ = false;
    // whether the encoder was started anew since the last check
    bool encoder_restarted_ = false;
    // how many checks were logged since then
    int encoder_checks_logged_ = 0;
    // the file and start time of the recording that is running or stopping
    std::filesystem::path recording_path_;
    Clock::time_point recording_started_;

    // held while a callback runs, so replacing the listener waits for it
    std::mutex listener_mutex_;
    core::EngineListener* listener_ = nullptr;

    // its tasks use the members above, so it is destroyed (and drained) after the reaper
    EventThread events_;
    // it posts to the event thread as it destroys the outputs still waiting
    OutputReaper reaper_;
    // last member, destroyed first: it posts to the event thread when a file is done
    FileFinisher finisher_;
};

} // namespace sentiment::obs

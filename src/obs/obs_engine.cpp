// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_engine.hpp"

#include "obs/clip_folder.hpp"
#include "obs/mp4_duration.hpp"
#include "obs/recording_path.hpp"
#include "obs/stop_reason.hpp"

#include <algorithm>
#include <ctime>
#include <exception>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace sentiment::obs {

using core::EngineErrc;
using core::EngineError;

namespace {

// why nothing can be saved or recorded in standby
constexpr const char* kInStandby =
    "nothing is being recorded: the engine is waiting for a game or something else to capture";

// the local time now, for naming a recording
std::tm local_time_now()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    return local;
}

} // namespace

// no output exists until one is started
ObsEngine::ObsEngine(OutputFactories factories, const ObsEngineSettings& settings)
    : factories_{std::move(factories)}
    , settings_{settings}
{
}

// stops the outputs first, then waits until every output handed to the reaper is destroyed and its
// gone handler has run, so no task of the event thread can still submit to the reaper or the
// finisher when the members go (file work is submitted before the gone handler of its output, which
// the finisher then completes while it is destroyed). an output is destroyed either way (when it stops or at the timeout), and that ends a
// save still waiting, so every accepted save is reported before this returns
ObsEngine::~ObsEngine()
{
    std::unique_lock lock{mutex_};
    // a late clip had its time, and libobs may not write it for long
    drop_save_ = save_.saving() && Clock::now() - save_begun_ >= settings_.save_timeout;
    begin_stop(buffer_, &ObsEngine::on_buffer_stop_timeout);
    begin_stop(recording_, &ObsEngine::on_recording_stop_timeout);
    changed_.wait_until(lock, Clock::now() + settings_.stop_timeout, [this] {
        return buffer_.lifecycle.state() == core::OutputState::stopped &&
               recording_.lifecycle.state() == core::OutputState::stopped && !save_.saving();
    });
    std::unique_ptr<ReplayOutput> buffer = take_output(buffer_);
    std::unique_ptr<RecordingOutput> recording = take_output(recording_);
    lock.unlock();
    retire(std::move(buffer), &ObsEngine::on_buffer_output_gone);
    retire(std::move(recording), &ObsEngine::on_recording_output_gone);

    lock.lock();
    changed_.wait(lock, [this] { return buffer_.retiring == 0 && recording_.retiring == 0; });
}

// the lifecycle reserves the output while libobs starts it without the mutex, so a second arm
// can't begin meanwhile. in standby it only notes that the buffer is wanted
void ObsEngine::arm_buffer()
{
    std::unique_lock lock{mutex_};
    try {
        if (reserve_start(buffer_, lock) == OutputLifecycle::StartResult::already_running) {
            throw EngineError{EngineErrc::already_armed, "the replay buffer is already armed"};
        }
    } catch (const EngineError& error) {
        if (error.code() != EngineErrc::in_standby) {
            throw;
        }
        buffer_waiting_ = true;
        return;
    }
    const std::uint64_t generation = buffer_.lifecycle.generation();
    lock.unlock();

    std::unique_ptr<ReplayOutput> output;
    std::optional<std::string> failure = start_output(buffer_, output, [&] {
        if (!factories_.replay) {
            throw std::runtime_error{"the replay buffer isn't available"};
        }
        return factories_.replay(ReplayOutputEvents{
            .stopped =
                [this, generation](int code) {
                    events_.post([this, generation, code] { on_buffer_output_stopped(generation, code); });
                },
            .saved =
                [this](std::filesystem::path path) {
                    events_.post([this, path = std::move(path)] { on_output_saved(path); });
                },
        });
    });

    lock.lock();
    failure = settle_start(buffer_, output, std::move(failure), "replay buffer");
    if (failure) {
        lock.unlock();
        retire(std::move(output), &ObsEngine::on_buffer_output_gone);
        throw EngineError{EngineErrc::start_failed, *failure};
    }
    // the output was made with the directory the engine started with
    if (!settings_.clip_directory.empty()) {
        buffer_.output->set_clip_directory(settings_.clip_directory);
    }
    // posted, so it stays in order with the events of a stop that follows right away
    events_.post([this] { notify([](core::EngineListener& listener) { listener.on_buffer_armed(); }); });
}

// libobs is called with the mutex held: stop and save only queue the request. in standby the buffer
// is off already, and stays off when that ends
void ObsEngine::disarm_buffer()
{
    std::lock_guard lock{mutex_};
    if (!begin_stop(buffer_, &ObsEngine::on_buffer_stop_timeout)) {
        if (standby_) {
            buffer_waiting_ = false;
            return;
        }
        throw EngineError{EngineErrc::not_armed, "the replay buffer isn't armed"};
    }
}

// accepts the save only while the buffer is active, and only one at a time. the app is asked for
// first, as the engine's lock isn't held around calls outside it; a clip is never lost over its name
void ObsEngine::save_clip()
{
    std::string app;
    try {
        app = factories_.visible_app ? factories_.visible_app() : std::string{};
    } catch (const std::exception&) {
        // saved as a clip of no app
    }
    std::lock_guard lock{mutex_};
    if (standby_) {
        throw EngineError{EngineErrc::in_standby, kInStandby};
    }
    if (buffer_.lifecycle.state() != core::OutputState::active) {
        throw EngineError{EngineErrc::not_armed, "the replay buffer isn't armed"};
    }
    const Clock::time_point now = Clock::now();
    if (!save_.begin_save(now + settings_.save_timeout)) {
        throw EngineError{EngineErrc::save_in_progress, "a clip is still being saved"};
    }
    save_begun_ = now;
    save_limit_ = now + std::max(settings_.longest_save, settings_.save_timeout);
    if (changing_) {
        hurry_save();
    }
    save_timer_ = events_.post_after(settings_.save_timeout, [this] { on_save_timeout(); });
    // posted before the output is asked, so it runs ahead of whatever the save ends with
    events_.post([this] { notify([](core::EngineListener& listener) { listener.on_clip_save_started(); }); });
    buffer_.output->save(app);
}

// the lock isn't held while the files are read
core::ClipPage ObsEngine::clips(std::size_t limit, std::size_t offset) const
{
    std::unique_lock lock{mutex_};
    const std::filesystem::path directory = settings_.clip_directory;
    lock.unlock();
    return directory.empty() ? core::ClipPage{} : list_clips(directory, limit, offset);
}

// the file is named after the time, in the recordings folder, before the output starts
core::RecordingInfo ObsEngine::start_recording()
{
    std::unique_lock lock{mutex_};
    if (!factories_.recording) {
        throw EngineError{EngineErrc::start_failed, "recording isn't available"};
    }
    if (settings_.recordings_directory.empty()) {
        throw EngineError{EngineErrc::start_failed, "no folder is set for recordings"};
    }
    if (reserve_start(recording_, lock) == OutputLifecycle::StartResult::already_running) {
        throw EngineError{EngineErrc::already_recording, "a recording is already running"};
    }
    const std::uint64_t generation = recording_.lifecycle.generation();
    const std::filesystem::path directory = settings_.recordings_directory;
    lock.unlock();

    std::filesystem::path path;
    std::optional<std::string> failure;
    try {
        path = unique_recording_path(directory, local_time_now());
    } catch (const std::exception& error) {
        // anything thrown here must still settle the start, or recording stays reserved for good
        failure = std::string{"can't use the recordings folder: "} + error.what();
    }
    std::unique_ptr<RecordingOutput> output;
    if (!failure) {
        failure = start_output(recording_, output, [&] {
            return factories_.recording(path, RecordingOutputEvents{
                                                  .stopped =
                                                      [this, generation](int code) {
                                                          events_.post([this, generation, code] {
                                                              on_recording_output_stopped(generation, code);
                                                          });
                                                      },
                                              });
        });
    }

    lock.lock();
    failure = settle_start(recording_, output, std::move(failure), "recording");
    if (failure) {
        lock.unlock();
        retire(std::move(output), &ObsEngine::on_recording_output_gone);
        throw EngineError{EngineErrc::start_failed, *failure};
    }
    recording_path_ = path;
    recording_started_ = Clock::now();
    events_.post([this, path] {
        notify([&](core::EngineListener& listener) { listener.on_recording_started(core::RecordingInfo{path}); });
    });
    return core::RecordingInfo{path};
}

// the stop is a request; the recording ends with the stopped event
void ObsEngine::stop_recording()
{
    std::lock_guard lock{mutex_};
    if (!begin_stop(recording_, &ObsEngine::on_recording_stop_timeout)) {
        throw EngineError{EngineErrc::not_recording, "no recording is active"};
    }
}

// the save is waited for because a stop cuts off one that libobs hasn't begun to write; it ends within
// its timeout. the change runs without the lock, and the flag keeps every start out until it is done
core::BufferRestart ObsEngine::reconfigure(const std::function<void()>& change)
{
    core::BufferRestart result;
    std::unique_lock lock{mutex_};
    // whether a recording that is starting is in the way shows once it has started or failed
    changed_.wait(lock, [this] { return !changing_ && !recording_.starting; });
    if (recording_.lifecycle.state() != core::OutputState::stopped) {
        result.refused_for_recording = true;
        return result;
    }
    changing_ = true;
    hurry_save();
    changed_.wait(lock, [this] { return !buffer_.starting && !save_.saving(); });
    const bool armed = begin_stop(buffer_, &ObsEngine::on_buffer_stop_timeout);
    changed_.wait(lock, [this] { return buffer_.lifecycle.state() == core::OutputState::stopped; });
    const bool gone = changed_.wait_until(lock, Clock::now() + settings_.destroy_timeout, [this] {
        return buffer_.retiring == 0 && recording_.retiring == 0;
    });
    lock.unlock();

    try {
        if (!gone) {
            throw std::runtime_error{"the previous output is still being closed"};
        }
        change();
    } catch (const std::exception& error) {
        result.change_problem = error.what();
    }

    lock.lock();
    changing_ = false;
    changed_.notify_all();
    lock.unlock();
    if (armed) {
        try {
            arm_buffer();
            result.restarted = true;
        } catch (const EngineError& error) {
            // a client that armed it first did the same
            result.restarted = error.code() == EngineErrc::already_armed;
            result.arm_problem = result.restarted ? std::string{} : error.what();
        }
    }
    return result;
}

// an output that is starting gets the directory once it has started
void ObsEngine::set_clip_directory(const std::filesystem::path& directory)
{
    const std::lock_guard lock{mutex_};
    settings_.clip_directory = directory;
    if (buffer_.output) {
        buffer_.output->set_clip_directory(directory);
    }
}

// read when a recording starts
void ObsEngine::set_recordings_directory(const std::filesystem::path& directory)
{
    const std::lock_guard lock{mutex_};
    settings_.recordings_directory = directory;
}

// a snapshot under the mutex
core::EngineStatus ObsEngine::status() const
{
    // asked first: the capture locks for itself, so the engine's lock isn't held around it
    std::string monitor = factories_.monitors ? factories_.monitors->current() : std::string{};
    const bool stand_in = factories_.monitors && factories_.monitors->standing_in();
    core::EngineStatus status;
    status.monitor = std::move(monitor);
    status.monitor_stand_in = stand_in;
    if (factories_.audio) {
        status.desktop_audio = factories_.audio->current(core::AudioKind::desktop);
        status.microphone = factories_.audio->current(core::AudioKind::microphone);
        status.desktop_audio_stand_in = factories_.audio->standing_in(core::AudioKind::desktop);
        status.microphone_stand_in = factories_.audio->standing_in(core::AudioKind::microphone);
    }
    if (factories_.windows) {
        status.target = factories_.windows->target();
    }
    std::lock_guard lock{mutex_};
    status.buffer_waiting = buffer_waiting_;
    status.buffer = buffer_.lifecycle.state();
    status.recording = recording_.lifecycle.state();
    status.saving_clip = save_.saving();
    status.encoder_behind = encoder_load_.behind();
    return status;
}

// without a capture there is nothing to list
std::vector<core::AudioDevice> ObsEngine::audio_devices(core::AudioKind kind) const
{
    return factories_.audio ? factories_.audio->devices(kind) : std::vector<core::AudioDevice>{};
}

// the outputs aren't touched: they record whatever the sources hear
void ObsEngine::select_audio_device(core::AudioKind kind, const std::string& id)
{
    if (!factories_.audio) {
        throw EngineError{EngineErrc::audio_not_switchable, "the engine has no audio to choose"};
    }
    if (factories_.audio->select(kind, id)) {
        events_.post([this, kind, id] {
            notify([&](core::EngineListener& listener) { listener.on_audio_device_changed(kind, id); });
        });
    }
}

// without a capture there is nothing to list
std::vector<core::Monitor> ObsEngine::monitors() const
{
    return factories_.monitors ? factories_.monitors->monitors() : std::vector<core::Monitor>{};
}

// the outputs aren't touched: they record whatever the capture shows. in standby it is told even if it
// was the chosen one already, as only now it is captured
void ObsEngine::select_monitor(const std::string& id)
{
    if (!factories_.monitors) {
        throw EngineError{EngineErrc::monitor_not_switchable, "the engine has no screen to choose"};
    }
    const std::lock_guard target_lock{target_mutex_};
    const bool changed = factories_.monitors->select(id);
    const bool standby = in_standby();
    if (standby) {
        factories_.windows->capture(std::nullopt);
    }
    if (changed || standby) {
        events_.post([this, id] { notify([&](core::EngineListener& listener) { listener.on_monitor_changed(id); }); });
    }
    if (standby) {
        end_standby();
    }
}

// the outputs aren't touched here either, except for standby. a target that is refused leaves the
// engine in standby
void ObsEngine::set_capture_target(const std::optional<core::CaptureTarget>& target)
{
    if (!factories_.windows) {
        if (target) {
            throw EngineError{EngineErrc::monitor_not_switchable, "the engine started with no monitor to capture"};
        }
        return;
    }
    const std::lock_guard target_lock{target_mutex_};
    if (target && target->kind == core::CaptureTarget::Kind::standby) {
        enter_standby();
        return;
    }
    factories_.windows->capture(target);
    if (in_standby()) {
        end_standby();
    }
}

// only changed with the target lock held
bool ObsEngine::in_standby() const
{
    const std::lock_guard lock{mutex_};
    return standby_;
}

// the capture goes first, so nothing is captured while the outputs stop. a buffer that is starting, or
// stopped for a change (see reconfigure), counts as armed. the save is waited for because a stop cuts
// off one that libobs hasn't begun to write
void ObsEngine::enter_standby()
{
    if (in_standby()) {
        return;
    }
    factories_.windows->capture(core::CaptureTarget{.kind = core::CaptureTarget::Kind::standby});
    report_target();
    std::unique_lock lock{mutex_};
    standby_ = true;
    // a start that waits for something is refused now
    changed_.notify_all();
    changed_.wait(lock, [this] { return !recording_.starting; });
    begin_stop(recording_, &ObsEngine::on_recording_stop_timeout);
    hurry_save();
    changed_.wait(lock, [this] { return !buffer_.starting && !save_.saving(); });
    if (begin_stop(buffer_, &ObsEngine::on_buffer_stop_timeout)) {
        buffer_waiting_ = true;
    }
    changed_.wait(lock, [this] {
        return buffer_.lifecycle.state() == core::OutputState::stopped &&
               recording_.lifecycle.state() == core::OutputState::stopped;
    });
}

// the buffer is armed without the lock, as arming takes it
void ObsEngine::end_standby()
{
    report_target();
    std::unique_lock lock{mutex_};
    standby_ = false;
    const bool arm = std::exchange(buffer_waiting_, false);
    lock.unlock();
    if (!arm) {
        return;
    }
    try {
        arm_buffer();
    } catch (const EngineError& error) {
        // someone else armed it first
        if (error.code() != EngineErrc::already_armed) {
            throw;
        }
    }
}

// read now, so a target that is gone by then is still told as it was
void ObsEngine::report_target()
{
    events_.post([this, target = factories_.windows->target()] {
        notify([&](core::EngineListener& listener) { listener.on_capture_target_changed(target); });
    });
}

// takes the listener lock, so it waits for a callback that is running
void ObsEngine::set_listener(core::EngineListener* listener)
{
    std::lock_guard lock{listener_mutex_};
    listener_ = listener;
}

// a stop or an old output in the way is waited for, so a start never overlaps the output it follows.
// an old output that isn't destroyed within the destroy timeout fails the start
template <typename OutputT>
OutputLifecycle::StartResult ObsEngine::reserve_start(Slot<OutputT>& slot, std::unique_lock<std::mutex>& lock)
{
    // set once there is an output to wait for, so the stop before it doesn't use up the time
    std::optional<Clock::time_point> give_up;
    for (;;) {
        if (standby_) {
            throw EngineError{EngineErrc::in_standby, kInStandby};
        }
        if (changing_) {
            changed_.wait(lock);
            continue;
        }
        if (slot.retiring > 0) {
            if (!give_up) {
                give_up = Clock::now() + settings_.destroy_timeout;
            }
            if (changed_.wait_until(lock, *give_up) == std::cv_status::timeout && slot.retiring > 0) {
                throw EngineError{EngineErrc::start_failed, "the previous output is still being closed"};
            }
            continue;
        }
        const OutputLifecycle::StartResult result = slot.lifecycle.begin_start();
        if (result == OutputLifecycle::StartResult::stop_in_progress) {
            changed_.wait(lock);
            continue;
        }
        slot.starting = result == OutputLifecycle::StartResult::reserved;
        return result;
    }
}

// the retry stops when the other output runs: the encoders are shared, so changing the video
// encoder under it isn't possible
template <typename OutputT, typename Make>
std::optional<std::string> ObsEngine::start_output(Slot<OutputT>& slot, std::unique_ptr<OutputT>& output, Make make)
{
    try {
        output = make();
        std::optional<std::string> failure = output->start();
        while (failure && other_output_idle(slot) && output->use_fallback_encoder()) {
            failure = output->start();
        }
        return failure;
    } catch (const std::exception& error) {
        return std::string{error.what()};
    }
}

// a stop during the start counts as a failed start: the caller reports that, with no stop event
template <typename OutputT>
std::optional<std::string> ObsEngine::settle_start(Slot<OutputT>& slot, std::unique_ptr<OutputT>& output,
                                                   std::optional<std::string> failure, const char* name)
{
    slot.starting = false;
    if (failure) {
        slot.lifecycle.abort_start();
    } else if (slot.lifecycle.finish_start()) {
        failure = std::string{"the "} + name + " stopped while starting";
    } else {
        slot.output = std::move(output);
        watch_encoder();
        changed_.notify_all();
        return std::nullopt;
    }
    // the caller retires it: until it is gone it still holds the encoders
    if (output) {
        ++slot.retiring;
    }
    changed_.notify_all();
    return failure;
}

// the stop is a request to libobs; the stop timer ends it if libobs never answers
template <typename OutputT>
bool ObsEngine::begin_stop(Slot<OutputT>& slot, void (ObsEngine::*on_timeout)())
{
    if (!slot.lifecycle.request_stop(Clock::now() + settings_.stop_timeout)) {
        return false;
    }
    slot.stop_timer = events_.post_after(settings_.stop_timeout, [this, on_timeout] { (this->*on_timeout)(); });
    ask_to_stop(*slot.output);
    return true;
}

// the footage is dropped either way, so there is nothing to wait for, unless a clip is still to be
// written: libobs writes it once the encoder has reached the moment of the save
void ObsEngine::ask_to_stop(ReplayOutput& output)
{
    if (save_.saving() && !drop_save_) {
        output.stop();
    } else {
        output.stop_at_once();
    }
}

// the file needs everything up to now
void ObsEngine::ask_to_stop(RecordingOutput& output)
{
    output.stop();
}

// counts the output as retiring, so starting waits for it
template <typename OutputT>
std::unique_ptr<OutputT> ObsEngine::take_output(Slot<OutputT>& slot)
{
    if (slot.output) {
        ++slot.retiring;
    }
    return std::move(slot.output);
}

// the destroy runs on the reaper thread, so a slow or stuck one holds up neither the event thread
// nor the timers. a stop is reported before the output is destroyed where a slow destroy mustn't
// hold the report up, and as then, after it, where the report promises that the file is closed
template <typename OutputT>
void ObsEngine::retire(std::unique_ptr<OutputT> output, void (ObsEngine::*on_gone)(), std::function<void()> then)
{
    if (!output) {
        return;
    }
    reaper_.submit(std::move(output), [this, on_gone, then = std::move(then)]() mutable {
        events_.post([this, on_gone, then = std::move(then)] {
            if (then) {
                then();
            }
            (this->*on_gone)();
        });
    });
}

// an output counts until it is destroyed, not only while it runs
template <typename OutputT>
bool ObsEngine::busy(const Slot<OutputT>& slot)
{
    return slot.starting || slot.retiring > 0 || slot.lifecycle.state() != core::OutputState::stopped;
}

// checked under the lock, since the other output starts and stops on other threads
template <typename OutputT>
bool ObsEngine::other_output_idle(const Slot<OutputT>& /*slot*/) const
{
    std::lock_guard lock{mutex_};
    if constexpr (std::is_same_v<OutputT, ReplayOutput>) {
        return !busy(recording_);
    } else {
        return !busy(buffer_);
    }
}

// the counts go on while nothing encodes, so they are taken as they are now. an output that follows
// another within a check isn't noticed there, so it is noted here
void ObsEngine::watch_encoder()
{
    if (!factories_.frame_counts) {
        return;
    }
    if (watching_encoder_) {
        encoder_restarted_ = encoder_restarted_ || buffer_.lifecycle.state() == core::OutputState::stopped ||
                             recording_.lifecycle.state() == core::OutputState::stopped;
        return;
    }
    watching_encoder_ = true;
    encoder_restarted_ = false;
    encoder_checks_logged_ = 0;
    encoder_load_.restart(factories_.frame_counts());
    events_.post_after(settings_.encoder_check_interval, [this] { on_encoder_check(); });
}

// the counts are read under the lock: the video can't be set up anew while an output runs, and none
// can stop meanwhile. without an output nothing is behind
void ObsEngine::on_encoder_check()
{
    std::unique_lock lock{mutex_};
    bool changed = false;
    std::string line;
    if (buffer_.lifecycle.state() == core::OutputState::stopped &&
        recording_.lifecycle.state() == core::OutputState::stopped) {
        watching_encoder_ = false;
        changed = encoder_load_.behind().has_value();
        encoder_load_.restart({});
    } else {
        if (std::exchange(encoder_restarted_, false)) {
            changed = encoder_load_.behind().has_value();
            encoder_load_.restart(factories_.frame_counts());
            encoder_checks_logged_ = 0;
        } else {
            changed = encoder_load_.update(factories_.frame_counts());
            if (is_notable(encoder_load_.last_check()) && encoder_checks_logged_ < kEncoderChecksToLog) {
                ++encoder_checks_logged_;
                line = describe(encoder_load_.last_check());
            }
            wait_for_late_clip();
        }
        events_.post_after(settings_.encoder_check_interval, [this] { on_encoder_check(); });
    }
    const std::optional<core::EncoderBehindCause> cause = encoder_load_.behind();
    lock.unlock();

    if (!line.empty() && factories_.log) {
        factories_.log(line);
    }
    if (changed) {
        notify([&](core::EngineListener& listener) { listener.on_encoder_behind_changed(cause); });
    }
}

// the output is destroyed outside the mutex: libobs finishes a clip being written first
void ObsEngine::on_buffer_output_stopped(std::uint64_t generation, int code)
{
    std::unique_lock lock{mutex_};
    const auto reason = buffer_.lifecycle.on_stopped(generation, to_stop_reason(code));
    if (!reason) {
        return;
    }
    if (buffer_.stop_timer) {
        events_.cancel(*buffer_.stop_timer);
        buffer_.stop_timer.reset();
    }
    std::unique_ptr<ReplayOutput> output = take_output(buffer_);
    changed_.notify_all();
    lock.unlock();

    notify([&](core::EngineListener& listener) { listener.on_buffer_stopped(*reason); });
    retire(std::move(output), &ObsEngine::on_buffer_output_gone);
}

// the encoder is as many seconds before now as it is behind, so it hasn't reached the save if that is
// longer ago than the save. one that gets nothing done isn't on its way
void ObsEngine::wait_for_late_clip()
{
    const EncoderLoad::Check& check = encoder_load_.last_check();
    const Clock::time_point now = Clock::now();
    if (check.encoded > 0 && std::chrono::duration<double>{check.seconds_behind} > now - save_begun_) {
        save_.set_deadline(std::min(now + settings_.save_timeout, save_limit_));
    }
}

// a deadline that is set already comes no later than that
void ObsEngine::hurry_save()
{
    save_limit_ = std::min(save_limit_, Clock::now() + settings_.save_timeout);
}

// ends the save and reports the clip
void ObsEngine::on_output_saved(const std::filesystem::path& path)
{
    std::unique_lock lock{mutex_};
    if (!save_.on_saved()) {
        return;
    }
    if (save_timer_) {
        events_.cancel(*save_timer_);
        save_timer_.reset();
    }
    changed_.notify_all();
    lock.unlock();

    // the length is read and the file finished on the finisher thread, as that is file I/O
    finish_file_later(
        path,
        [this](const std::filesystem::path& file) {
            FinishedFile finished{file, read_mp4_duration(file).value_or(std::chrono::milliseconds{0})};
            if (factories_.finish_file) {
                finished.file = factories_.finish_file(file);
            }
            return finished;
        },
        [this](const FinishedFile& finished) {
            const core::ClipInfo clip{finished.file, finished.duration};
            notify([&](core::EngineListener& listener) { listener.on_clip_saved(clip); });
        });
}

// the work may throw: the file is then reported as it is
void ObsEngine::finish_file_later(const std::filesystem::path& file,
                                  std::function<FinishedFile(const std::filesystem::path&)> work,
                                  std::function<void(const FinishedFile&)> done)
{
    finisher_.submit([this, file, work = std::move(work), done = std::move(done)]() mutable {
        FinishedFile finished{file, std::chrono::milliseconds{0}};
        try {
            finished = work(file);
        } catch (...) {
            // reported as it is
        }
        events_.post([this, finished = std::move(finished), done = std::move(done)] {
            done(finished);
        });
    });
}

// the stuck output is destroyed after the report, so the report isn't held up by it
void ObsEngine::on_buffer_stop_timeout()
{
    std::unique_lock lock{mutex_};
    buffer_.stop_timer.reset();
    const auto reason = buffer_.lifecycle.expire(Clock::now());
    if (!reason) {
        return;
    }
    std::unique_ptr<ReplayOutput> output = take_output(buffer_);
    changed_.notify_all();
    lock.unlock();

    notify([&](core::EngineListener& listener) { listener.on_buffer_stopped(*reason); });
    retire(std::move(output), &ObsEngine::on_buffer_output_gone);
}

// a save still waiting can't finish once the output is gone
void ObsEngine::on_buffer_output_gone()
{
    std::unique_lock lock{mutex_};
    --buffer_.retiring;
    const auto outcome = save_.on_failed(core::SaveFailure::write_failed);
    if (outcome && save_timer_) {
        events_.cancel(*save_timer_);
        save_timer_.reset();
    }
    changed_.notify_all();
    lock.unlock();

    if (outcome) {
        notify([&](core::EngineListener& listener) { listener.on_clip_save_failed(core::SaveFailure::write_failed); });
    }
}

// abandons the save and reports it as timed out, or looks again at a deadline that was moved
void ObsEngine::on_save_timeout()
{
    std::unique_lock lock{mutex_};
    save_timer_.reset();
    const Clock::time_point now = Clock::now();
    const auto outcome = save_.expire(now);
    if (!outcome) {
        if (const auto deadline = save_.deadline()) {
            save_timer_ = events_.post_after(std::chrono::ceil<std::chrono::milliseconds>(*deadline - now),
                                             [this] { on_save_timeout(); });
        }
        return;
    }
    // libobs writes a clip once the encoder has reached the moment it was asked for
    core::SaveFailure failure = *outcome->failure;
    if (const auto cause = encoder_load_.struggling()) {
        failure = *cause == core::EncoderBehindCause::pc_busy ? core::SaveFailure::pc_busy
                                                              : core::SaveFailure::encoder_behind;
    }
    changed_.notify_all();
    lock.unlock();

    notify([&](core::EngineListener& listener) { listener.on_clip_save_failed(failure); });
}

// XXX(mp4-output-stop-before-file-closed): libobs signals stop before it closes the file, so the
// recording is reported only after the output is destroyed, which closes it
void ObsEngine::on_recording_output_stopped(std::uint64_t generation, int code)
{
    std::unique_lock lock{mutex_};
    const auto reason = recording_.lifecycle.on_stopped(generation, to_stop_reason(code));
    if (!reason) {
        return;
    }
    if (recording_.stop_timer) {
        events_.cancel(*recording_.stop_timer);
        recording_.stop_timer.reset();
    }
    const core::RecordingInfo info{recording_path_,
                                   std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - recording_started_)};
    std::unique_ptr<RecordingOutput> output = take_output(recording_);
    changed_.notify_all();
    lock.unlock();

    // normally reported once the output is destroyed. if that takes longer than the destroy
    // timeout the timer reports it as timed_out instead, and the report that follows is dropped
    auto report = std::make_shared<PendingReport>();
    report->send = [this, info](core::StopReason sent, const std::filesystem::path& file) {
        const core::RecordingInfo reported{file, info.duration};
        notify([&](core::EngineListener& listener) { listener.on_recording_stopped(reported, sent); });
    };
    report->reason = *reason;
    report->timer = events_.post_after(settings_.destroy_timeout,
                                       [report, file = info.path] { report->fire(core::StopReason::timed_out, file); });
    retire(std::move(output), &ObsEngine::on_recording_output_gone, [this, report, file = info.path] {
        events_.cancel(report->timer);
        if (report->sent) {
            // the destroy timeout already reported the recording as it was: its file is left alone
            return;
        }
        if (!factories_.finish_file) {
            report->fire(report->reason, file);
            return;
        }
        finish_file_later(
            file,
            [this](const std::filesystem::path& recorded) { return FinishedFile{factories_.finish_file(recorded), {}}; },
            [report](const FinishedFile& finished) { report->fire(report->reason, finished.file); });
    });
}

// the stuck output is destroyed after the report, so the report isn't held up by it; the file may
// not be closed yet, which the reason (timed_out) says
void ObsEngine::on_recording_stop_timeout()
{
    std::unique_lock lock{mutex_};
    recording_.stop_timer.reset();
    const auto reason = recording_.lifecycle.expire(Clock::now());
    if (!reason) {
        return;
    }
    const core::RecordingInfo info{recording_path_,
                                   std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - recording_started_)};
    std::unique_ptr<RecordingOutput> output = take_output(recording_);
    changed_.notify_all();
    lock.unlock();

    notify([&](core::EngineListener& listener) { listener.on_recording_stopped(info, *reason); });
    retire(std::move(output), &ObsEngine::on_recording_output_gone);
}

// lets a waiting start go on
void ObsEngine::on_recording_output_gone()
{
    std::lock_guard lock{mutex_};
    --recording_.retiring;
    changed_.notify_all();
}

// calls the listener, if there is one, with the listener lock held
template <typename Fn>
void ObsEngine::notify(Fn&& fn)
{
    std::lock_guard lock{listener_mutex_};
    if (listener_) {
        fn(*listener_);
    }
}

} // namespace sentiment::obs

// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/obs_engine.hpp"

#include "obs/stop_reason.hpp"

#include <exception>
#include <string>
#include <utility>

namespace sentiment::obs {

using core::EngineErrc;
using core::EngineError;

// no output exists until the buffer is armed
ObsEngine::ObsEngine(ReplayOutputFactory factory, const ObsEngineSettings& settings)
    : factory_{std::move(factory)}
    , settings_{settings}
{
}

// stops the output first, so nothing is left to post to the event thread when the members go. the
// output is destroyed either way (when it stops or at the timeout), and that ends a save still
// waiting, so every accepted save is reported before this returns
ObsEngine::~ObsEngine()
{
    {
        std::unique_lock lock{mutex_};
        if (buffer_.request_stop(Clock::now() + settings_.stop_timeout)) {
            stop_timer_ = events_.post_after(settings_.stop_timeout, [this] { on_stop_timeout(); });
            output_->stop();
        }
        changed_.wait_until(lock, Clock::now() + settings_.stop_timeout,
                            [this] { return buffer_.state() == core::OutputState::stopped && !save_.saving(); });
    }
    std::unique_lock lock{mutex_};
    std::unique_ptr<ReplayOutput> output = take_output();
    lock.unlock();
    retire(std::move(output));
}

// the lifecycle reserves the output while libobs starts it without the mutex, so a second arm
// can't begin meanwhile
void ObsEngine::arm_buffer()
{
    std::unique_lock lock{mutex_};
    OutputLifecycle::StartResult reserved;
    for (;;) {
        if (retiring_ > 0) {
            changed_.wait(lock);
        } else if ((reserved = buffer_.begin_start()) == OutputLifecycle::StartResult::stop_in_progress) {
            changed_.wait(lock);
        } else {
            break;
        }
    }
    if (reserved == OutputLifecycle::StartResult::already_running) {
        throw EngineError{EngineErrc::already_armed, "the replay buffer is already armed"};
    }
    const std::uint64_t generation = buffer_.generation();
    lock.unlock();

    std::unique_ptr<ReplayOutput> output;
    std::optional<std::string> failure;
    try {
        output = factory_(ReplayOutputEvents{
            .stopped =
                [this, generation](int code) {
                    events_.post([this, generation, code] { on_output_stopped(generation, code); });
                },
            .saved =
                [this](std::filesystem::path path) {
                    events_.post([this, path = std::move(path)] { on_output_saved(path); });
                },
        });
        failure = output->start();
        while (failure && output->use_fallback_encoder()) {
            failure = output->start();
        }
    } catch (const std::exception& error) {
        failure = error.what();
    }

    lock.lock();
    if (failure) {
        buffer_.abort_start();
    } else if (buffer_.finish_start()) {
        failure = "the replay buffer stopped while starting";
    } else {
        output_ = std::move(output);
        return;
    }
    changed_.notify_all();
    lock.unlock();
    output.reset();
    throw EngineError{EngineErrc::start_failed, *failure};
}

// libobs is called with the mutex held: stop and save only queue the request
void ObsEngine::disarm_buffer()
{
    std::lock_guard lock{mutex_};
    if (!buffer_.request_stop(Clock::now() + settings_.stop_timeout)) {
        throw EngineError{EngineErrc::not_armed, "the replay buffer isn't armed"};
    }
    stop_timer_ = events_.post_after(settings_.stop_timeout, [this] { on_stop_timeout(); });
    output_->stop();
}

// accepts the save only while the buffer is active, and only one at a time
void ObsEngine::save_clip()
{
    std::lock_guard lock{mutex_};
    if (buffer_.state() != core::OutputState::active) {
        throw EngineError{EngineErrc::not_armed, "the replay buffer isn't armed"};
    }
    if (!save_.begin_save(Clock::now() + settings_.save_timeout)) {
        throw EngineError{EngineErrc::save_in_progress, "a clip is still being saved"};
    }
    save_timer_ = events_.post_after(settings_.save_timeout, [this] { on_save_timeout(); });
    output_->save();
}

// recording comes with its own output; until then nothing can be started
core::RecordingInfo ObsEngine::start_recording()
{
    throw EngineError{EngineErrc::start_failed, "recording isn't supported yet"};
}

// nothing can be recording yet
void ObsEngine::stop_recording()
{
    throw EngineError{EngineErrc::not_recording, "no recording is active"};
}

// a snapshot under the mutex
core::EngineStatus ObsEngine::status() const
{
    std::lock_guard lock{mutex_};
    return core::EngineStatus{buffer_.state(), core::OutputState::stopped, save_.saving()};
}

// takes the listener lock, so it waits for a callback that is running
void ObsEngine::set_listener(core::EngineListener* listener)
{
    std::lock_guard lock{listener_mutex_};
    listener_ = listener;
}

// the output is destroyed outside the mutex: libobs finishes a clip being written first
void ObsEngine::on_output_stopped(std::uint64_t generation, int code)
{
    std::unique_lock lock{mutex_};
    const auto reason = buffer_.on_stopped(generation, to_stop_reason(code));
    if (!reason) {
        return;
    }
    if (stop_timer_) {
        events_.cancel(*stop_timer_);
        stop_timer_.reset();
    }
    std::unique_ptr<ReplayOutput> output = take_output();
    changed_.notify_all();
    lock.unlock();

    report_buffer_stopped(*reason);
    retire(std::move(output));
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

    notify([&](core::EngineListener& listener) { listener.on_clip_saved(core::ClipInfo{path}); });
}

// the stuck output is destroyed after the report, so the report isn't held up by it
void ObsEngine::on_stop_timeout()
{
    std::unique_lock lock{mutex_};
    stop_timer_.reset();
    const auto reason = buffer_.expire(Clock::now());
    if (!reason) {
        return;
    }
    std::unique_ptr<ReplayOutput> output = take_output();
    changed_.notify_all();
    lock.unlock();

    report_buffer_stopped(*reason);
    retire(std::move(output));
}

// counts the output as retiring, so arming waits for it
std::unique_ptr<ReplayOutput> ObsEngine::take_output()
{
    if (output_) {
        ++retiring_;
    }
    return std::move(output_);
}

// the stop is reported before the output is destroyed, so a slow destroy can't hold the report up
void ObsEngine::retire(std::unique_ptr<ReplayOutput> output)
{
    if (output) {
        output.reset();
        events_.post([this] { on_output_gone(); });
    }
}

void ObsEngine::on_output_gone()
{
    std::unique_lock lock{mutex_};
    --retiring_;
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

// abandons the save and reports it as timed out
void ObsEngine::on_save_timeout()
{
    std::unique_lock lock{mutex_};
    save_timer_.reset();
    const auto outcome = save_.expire(Clock::now());
    if (!outcome) {
        return;
    }
    changed_.notify_all();
    lock.unlock();

    notify([&](core::EngineListener& listener) { listener.on_clip_save_failed(*outcome->failure); });
}

// tells the listener the buffer stopped
void ObsEngine::report_buffer_stopped(core::StopReason reason)
{
    notify([&](core::EngineListener& listener) { listener.on_buffer_stopped(reason); });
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

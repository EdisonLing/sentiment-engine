// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/event_publisher.hpp"

#include "ipc/wire_format.hpp"

#include <boost/json.hpp>

#include <utility>

namespace sentiment::ipc {

// keeps the function that reaches the clients
EventPublisher::EventPublisher(std::function<void(std::string)> send)
    : send_{std::move(send)}
{
}

// nothing waits yet: only a start event begins the hold
void EventPublisher::hold_from_start()
{
    const std::lock_guard lock{mutex_};
    hold_from_start_ = true;
}

// everything waits, starting with the next event
void EventPublisher::hold()
{
    const std::lock_guard lock{mutex_};
    holding_ = true;
}

// events reported meanwhile wait for the lock, so they go out behind these
void EventPublisher::release()
{
    const std::lock_guard lock{mutex_};
    hold_from_start_ = false;
    holding_ = false;
    for (std::string& message : held_) {
        send_(std::move(message));
    }
    held_.clear();
}

// sent with the lock held, which send_ allows by returning quickly
void EventPublisher::publish(std::string message, bool starts_output)
{
    const std::lock_guard lock{mutex_};
    holding_ = holding_ || (hold_from_start_ && starts_output);
    if (holding_) {
        held_.push_back(std::move(message));
    } else {
        send_(std::move(message));
    }
}

// one save runs at a time, so a flag is enough
bool EventPublisher::clip_outcome_pending() const
{
    const std::lock_guard lock{mutex_};
    return clip_outcome_pending_;
}

// under the lock, as another thread asks
void EventPublisher::set_clip_outcome_pending(bool pending)
{
    const std::lock_guard lock{mutex_};
    clip_outcome_pending_ = pending;
}

// the event has no params
void EventPublisher::on_buffer_armed()
{
    publish(notification("buffer.armed", {}), true);
}

// the file being written
void EventPublisher::on_recording_started(const core::RecordingInfo& recording)
{
    publish(notification("recording.started", {{"path", path_text(recording.path)}}), true);
}

// the id of the monitor now captured
void EventPublisher::on_monitor_changed(const std::string& id)
{
    publish(notification("monitor.changed", {{"id", id}}));
}

// the target as engine.status shows it
void EventPublisher::on_capture_target_changed(const std::optional<core::CaptureTarget>& target)
{
    publish(notification("capture.target_changed", {{"target", capture_target_json(target)}}));
}

// the kind by name and the id now captured
void EventPublisher::on_audio_device_changed(core::AudioKind kind, const std::string& id)
{
    publish(notification("audio.changed", {{"kind", audio_kind_name(kind)}, {"id", id}}));
}

// whether it is behind now, and why if so
void EventPublisher::on_encoder_behind_changed(std::optional<core::EncoderBehindCause> cause)
{
    boost::json::object params{{"behind", cause.has_value()}};
    if (cause) {
        params["cause"] = encoder_behind_cause_name(*cause);
    }
    publish(notification("encoder.behind", std::move(params)));
}

// the event has no params
void EventPublisher::on_clip_save_started()
{
    set_clip_outcome_pending(true);
    publish(notification("clip.saving", {}));
}

// the length goes out in milliseconds
void EventPublisher::on_clip_saved(const core::ClipInfo& clip)
{
    publish(notification("clip.saved", {{"path", path_text(clip.path)}, {"duration_ms", clip.duration.count()}}));
    set_clip_outcome_pending(false);
}

// the reason goes out by name, and with it why the encoder was behind if that was it
void EventPublisher::on_clip_save_failed(core::SaveFailure failure)
{
    boost::json::object params{{"reason", save_failure_name(failure)}};
    if (failure == core::SaveFailure::encoder_behind) {
        params["cause"] = encoder_behind_cause_name(core::EncoderBehindCause::settings_too_high);
    } else if (failure == core::SaveFailure::pc_busy) {
        params["cause"] = encoder_behind_cause_name(core::EncoderBehindCause::pc_busy);
    }
    publish(notification("clip.save_failed", std::move(params)));
    set_clip_outcome_pending(false);
}

// the reason goes out by name
void EventPublisher::on_buffer_stopped(core::StopReason reason)
{
    publish(notification("buffer.stopped", {{"reason", stop_reason_name(reason)}}));
}

// the file, its length in milliseconds and the reason by name
void EventPublisher::on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason)
{
    publish(notification("recording.stopped", {{"path", path_text(recording.path)},
                                               {"duration_ms", recording.duration.count()},
                                               {"reason", stop_reason_name(reason)}}));
}

// the same fields as the reply to settings.apply
void EventPublisher::on_settings_applied(const core::AppliedSettings& settings)
{
    publish(notification("settings.applied", applied_settings_json(settings)));
}

} // namespace sentiment::ipc

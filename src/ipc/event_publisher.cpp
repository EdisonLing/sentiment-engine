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

// the event has no params
void EventPublisher::on_buffer_armed()
{
    send_(notification("buffer.armed", {}));
}

// the file being written
void EventPublisher::on_recording_started(const core::RecordingInfo& recording)
{
    send_(notification("recording.started", {{"path", path_text(recording.path)}}));
}

// the id of the monitor now captured
void EventPublisher::on_monitor_changed(const std::string& id)
{
    send_(notification("monitor.changed", {{"id", id}}));
}

// the kind by name and the id now captured
void EventPublisher::on_audio_device_changed(core::AudioKind kind, const std::string& id)
{
    send_(notification("audio.changed", {{"kind", audio_kind_name(kind)}, {"id", id}}));
}

// the event has no params
void EventPublisher::on_clip_save_started()
{
    send_(notification("clip.saving", {}));
}

// the length goes out in milliseconds
void EventPublisher::on_clip_saved(const core::ClipInfo& clip)
{
    send_(notification("clip.saved", {{"path", path_text(clip.path)}, {"duration_ms", clip.duration.count()}}));
}

// the reason goes out by name
void EventPublisher::on_clip_save_failed(core::SaveFailure failure)
{
    send_(notification("clip.save_failed", {{"reason", save_failure_name(failure)}}));
}

// the reason goes out by name
void EventPublisher::on_buffer_stopped(core::StopReason reason)
{
    send_(notification("buffer.stopped", {{"reason", stop_reason_name(reason)}}));
}

// the file, its length in milliseconds and the reason by name
void EventPublisher::on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason)
{
    send_(notification("recording.stopped", {{"path", path_text(recording.path)},
                                             {"duration_ms", recording.duration.count()},
                                             {"reason", stop_reason_name(reason)}}));
}

} // namespace sentiment::ipc

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"

#include <optional>
#include <string>

namespace sentiment::core {

// receives engine events; every callback has an empty default, so a listener overrides only the
// events it needs. callbacks run on engine threads (e.g. libobs threads), so they must be
// thread-safe and return quickly, handing real work to the listener's own thread
class EngineListener {
public:
    // listeners are destroyed through this base
    virtual ~EngineListener() = default;

    // the replay buffer started, after arm_buffer returned (so a listener never hears it before
    // the call that caused it is done)
    virtual void on_buffer_armed() {}

    // a recording started, after start_recording returned; the path is the file being written
    virtual void on_recording_started(const RecordingInfo& /*recording*/) {}

    // another monitor is captured from now on
    virtual void on_monitor_changed(const std::string& /*id*/) {}

    // standby began, or ended with this target (empty for the monitor). other changes of the target
    // aren't told
    virtual void on_capture_target_changed(const std::optional<CaptureTarget>& /*target*/) {}

    // another audio device (or the default, or none) is captured from now on
    virtual void on_audio_device_changed(AudioKind /*kind*/, const std::string& /*id*/) {}

    // the video encoder has been behind for a while, so clips may not be saved in time; again if it
    // turns out to have another cause. empty: it keeps up again
    virtual void on_encoder_behind_changed(std::optional<EncoderBehindCause> /*cause*/) {}

    // a clip save was accepted by save_clip; on_clip_saved or on_clip_save_failed follows
    virtual void on_clip_save_started() {}

    // a clip accepted by save_clip was written
    virtual void on_clip_saved(const ClipInfo& /*clip*/) {}

    // a clip accepted by save_clip couldn't be written; no clip file exists
    virtual void on_clip_save_failed(SaveFailure /*failure*/) {}

    // the replay buffer stopped, after disarm_buffer or on its own (e.g. encoder failure)
    virtual void on_buffer_stopped(StopReason /*reason*/) {}

    // a recording stopped and its file is closed, after stop_recording or on its own; the file is
    // complete when reason is requested, and may be partial or missing on a failure
    virtual void on_recording_stopped(const RecordingInfo& /*recording*/, StopReason /*reason*/) {}
};

} // namespace sentiment::core

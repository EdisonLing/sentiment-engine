// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_listener.hpp"

#include <iosfwd>
#include <mutex>
#include <optional>
#include <string>

namespace sentiment::app {

// prints one line per engine event, so someone running the engine from a terminal sees that a clip
// was saved (or why it wasn't) without any client connected
class ConsoleEngineListener final : public core::EngineListener {
public:
    // prints to the stream, which must outlive this
    explicit ConsoleEngineListener(std::ostream& out);

    // "capturing monitor <id>"
    void on_monitor_changed(const std::string& id) override;

    // "in standby: waiting for something to capture" or "standby ended"
    void on_capture_target_changed(const std::optional<core::CaptureTarget>& target) override;

    // "capturing <kind> from <device>", or "<kind> off"
    void on_audio_device_changed(core::AudioKind kind, const std::string& id) override;

    // "the encoder is too slow for this size and frame rate, ..." or "the encoder keeps up again"
    void on_encoder_behind_changed(std::optional<core::EncoderBehindCause> cause) override;

    // "clip saved: <path> (<seconds> s)"
    void on_clip_saved(const core::ClipInfo& clip) override;

    // "clip not saved: <why>"
    void on_clip_save_failed(core::SaveFailure failure) override;

    // "replay buffer stopped: <why>"
    void on_buffer_stopped(core::StopReason reason) override;

    // "recording stopped: <path> (<seconds> s), <why>"
    void on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason) override;

private:
    // writes the line and flushes, under the lock: events arrive from several engine threads
    void print(const std::string& line);

    std::ostream& out_;
    std::mutex mutex_;
};

} // namespace sentiment::app

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_error.hpp"
#include "core/engine_listener.hpp"
#include "core/engine_types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::core {

// the Sentiment primitives every capture backend provides (engine interface layer); IPC and
// hotkeys call this, never a backend directly, and no backend types appear here. every method is
// safe to call from any thread. methods marked async return once the request is accepted and
// always end in exactly one listener event, within a bounded time even if the backend stalls.
// refused or failed calls throw EngineError
class Engine {
public:
    // backends set up capture in their own constructors
    Engine() = default;

    // stops every output and waits, bounded by the stop timeouts, until recordings are finalized
    // and a clip save in progress finishes, so no accepted clip or recording is lost or unplayable
    virtual ~Engine() = default;

    // an engine owns capture resources, so it can't be copied
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // starts the replay buffer; may block while encoders start. waits for a stop in progress
    // first. throws already_armed, or start_failed with the backend's reason
    virtual void arm_buffer() = 0;

    // async: stops the replay buffer, ending with on_buffer_stopped; a clip save in progress still
    // finishes if the backend had started writing it, and otherwise ends with on_clip_save_failed
    // (write_failed). throws not_armed if the buffer is stopped or already stopping
    virtual void disarm_buffer() = 0;

    // async: saves the buffered footage up to this moment as a clip, ending with on_clip_saved or
    // on_clip_save_failed. never blocks, so hotkeys stay instant. throws not_armed, or
    // save_in_progress while an earlier save hasn't finished
    virtual void save_clip() = 0;

    // the clips in the clip folder, newest first: at most limit after leaving out the first offset.
    // reads files, so it can take a moment; throws std::exception if the folder can't be read
    virtual ClipPage clips(std::size_t limit, std::size_t offset) const = 0;

    // starts a recording and returns its file path; may block while encoders start. waits for a
    // stop in progress first. throws already_recording, or start_failed with the backend's reason
    virtual RecordingInfo start_recording() = 0;

    // async: stops the recording, ending with on_recording_stopped once the file is closed.
    // throws not_recording if no recording is active
    virtual void stop_recording() = 0;

    // the monitors that can be captured
    virtual std::vector<Monitor> monitors() const = 0;

    // captures this monitor from now on, without stopping any output, so the buffer keeps its
    // footage and a recording carries on; ends with on_monitor_changed unless it was already the
    // one captured. it ends standby like set_capture_target does. throws unknown_monitor or
    // monitor_not_switchable
    virtual void select_monitor(const std::string& id) = 0;

    // captures this window from now on in place of the monitor, without stopping any output; empty
    // for the monitor again, which is also what happens by itself once the target is gone. throws
    // unknown_window, or monitor_not_switchable.
    // standby also stops both outputs, once a clip being saved is finished, and blocks until they
    // stopped. anything else ends it and arms the buffer again if it was armed; if that fails the
    // target is captured all the same and this throws start_failed. on_capture_target_changed tells
    // of both
    virtual void set_capture_target(const std::optional<CaptureTarget>& target) = 0;

    // the devices of one kind that can be captured
    virtual std::vector<AudioDevice> audio_devices(AudioKind kind) const = 0;

    // captures this device from now on (or kDefaultAudioDevice, or kNoAudioDevice), without
    // stopping any output; ends with on_audio_device_changed unless it was already the choice.
    // throws unknown_audio_device or audio_not_switchable
    virtual void select_audio_device(AudioKind kind, const std::string& id) = 0;

    // what the engine is doing right now; never blocks
    virtual EngineStatus status() const = 0;

    // replaces the event listener, nullptr for none. returns once no callback to the old listener
    // is running, so it may be destroyed after; never call it from inside a callback
    virtual void set_listener(EngineListener* listener) = 0;
};

} // namespace sentiment::core

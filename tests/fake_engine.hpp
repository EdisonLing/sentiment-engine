// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sentiment::test {

// an engine that records the calls made to it and throws what a test tells it to, so the layers
// above the engine are tested without libobs
class FakeEngine : public core::Engine {
public:
    // the call, or the error to throw instead of doing it
    void arm_buffer() override { act("arm_buffer"); }
    void disarm_buffer() override { act("disarm_buffer"); }
    void save_clip() override { act("save_clip"); }
    void stop_recording() override { act("stop_recording"); }

    // notes what was asked for and returns the page below, or throws
    core::ClipPage clips(std::size_t limit, std::size_t offset) const override
    {
        asked_clips = {limit, offset};
        if (failure) {
            throw *failure;
        }
        return clip_page;
    }

    // returns the path below, or throws
    core::RecordingInfo start_recording() override
    {
        act("start_recording");
        return core::RecordingInfo{recording_path};
    }

    // returns the monitors below
    std::vector<core::Monitor> monitors() const override { return monitor_list; }

    // notes the id, or throws
    void select_monitor(const std::string& id) override
    {
        act("select_monitor");
        selected_monitor = id;
    }

    // notes the target, or throws
    void set_capture_target(const std::optional<core::CaptureTarget>& target) override
    {
        act("set_capture_target");
        capture_target = target;
    }

    // returns the devices below
    std::vector<core::AudioDevice> audio_devices(core::AudioKind) const override { return audio_list; }

    // notes the choice, or throws
    void select_audio_device(core::AudioKind kind, const std::string& id) override
    {
        act("select_audio_device");
        selected_audio = {kind, id};
    }

    // returns the status below, with the save tests can end from another thread
    core::EngineStatus status() const override
    {
        core::EngineStatus status = engine_status;
        status.saving_clip = status.saving_clip || saving_clip;
        return status;
    }

    // keeps the listener, which tests call to simulate engine events
    void set_listener(core::EngineListener* listener) override { this->listener = listener; }

    // the names of the calls made so far, in order
    std::vector<std::string> calls;
    // thrown by every call while set
    std::optional<core::EngineError> failure;
    std::filesystem::path recording_path = "C:\\Videos\\recording.mp4";
    core::EngineStatus engine_status;
    std::vector<core::Monitor> monitor_list;
    std::string selected_monitor;
    std::optional<core::CaptureTarget> capture_target;
    core::ClipPage clip_page;
    mutable std::pair<std::size_t, std::size_t> asked_clips;
    std::vector<core::AudioDevice> audio_list;
    std::optional<std::pair<core::AudioKind, std::string>> selected_audio;
    // a clip save in progress, for tests that end it while another thread asks for the status
    std::atomic<bool> saving_clip = false;
    core::EngineListener* listener = nullptr;
    // runs inside every call, before it ends, to simulate an event that comes from another thread
    // while a command is being handled
    std::function<void()> during_call;

private:
    // notes the call, then throws the failure if one is set
    void act(const char* name)
    {
        calls.push_back(name);
        if (during_call) {
            during_call();
        }
        if (failure) {
            throw *failure;
        }
    }
};

} // namespace sentiment::test

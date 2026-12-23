// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/translator.hpp"

#include "ipc/wire_format.hpp"

#include <boost/json.hpp>

#include <exception>
#include <utility>

namespace sentiment::ipc {

namespace {

// runs an engine call and turns its refusal into the command error with the code that fits it;
// start_failed has a different code for the buffer and the recording, so the caller names it
template <typename Call>
boost::json::value run_engine_call(int start_failed_code, Call&& call)
{
    try {
        return std::forward<Call>(call)();
    } catch (const core::EngineError& error) {
        int code = 0;
        switch (error.code()) {
        case core::EngineErrc::already_armed:
            code = kBufferAlreadyArmed;
            break;
        case core::EngineErrc::not_armed:
            code = kBufferNotArmed;
            break;
        case core::EngineErrc::save_in_progress:
            code = kClipSaveInProgress;
            break;
        case core::EngineErrc::already_recording:
            code = kAlreadyRecording;
            break;
        case core::EngineErrc::not_recording:
            code = kNotRecording;
            break;
        case core::EngineErrc::start_failed:
            code = start_failed_code;
            break;
        case core::EngineErrc::unknown_monitor:
            code = kUnknownMonitor;
            break;
        case core::EngineErrc::monitor_not_switchable:
            code = kMonitorNotSwitchable;
            break;
        case core::EngineErrc::unknown_audio_device:
            code = kUnknownAudioDevice;
            break;
        case core::EngineErrc::audio_not_switchable:
            code = kAudioNotSwitchable;
            break;
        }
        throw CommandError{code, error.what()};
    }
}

// the "kind" of the params, which both audio commands need
core::AudioKind audio_kind_param(const boost::json::value& params)
{
    const boost::json::object* fields = params.if_object();
    const boost::json::value* kind = fields != nullptr ? fields->if_contains("kind") : nullptr;
    for (const core::AudioKind candidate : {core::AudioKind::desktop, core::AudioKind::microphone}) {
        if (kind != nullptr && kind->is_string() &&
            std::string_view{kind->get_string()} == audio_kind_name(candidate)) {
            return candidate;
        }
    }
    throw CommandError{kInvalidParams, "\"kind\" must be \"desktop\" or \"microphone\""};
}

} // namespace

// registers every engine command with the dispatcher
Translator::Translator(core::Engine& engine, std::function<void()> request_shutdown,
                       std::function<void(const std::string&)> remember_monitor,
                       std::function<void(core::AudioKind, const std::string&)> remember_audio,
                       EventPublisher* events)
    : engine_{engine}
    , request_shutdown_{std::move(request_shutdown)}
    , remember_monitor_{std::move(remember_monitor)}
    , remember_audio_{std::move(remember_audio)}
    , events_{events}
{
    dispatcher_.add("engine.ping", [this](const boost::json::value& params) {
        return handle_ping(params);
    });
    dispatcher_.add("engine.shutdown", [this](const boost::json::value& params) {
        return handle_shutdown(params);
    });
    dispatcher_.add("engine.status", [this](const boost::json::value& params) {
        return handle_status(params);
    });
    dispatcher_.add("monitor.list", [this](const boost::json::value& params) {
        return handle_monitor_list(params);
    });
    dispatcher_.add("monitor.select", [this](const boost::json::value& params) {
        return handle_monitor_select(params);
    });
    dispatcher_.add("audio.list", [this](const boost::json::value& params) {
        return handle_audio_list(params);
    });
    dispatcher_.add("audio.select", [this](const boost::json::value& params) {
        return handle_audio_select(params);
    });
    add_start("buffer.arm", [this](const boost::json::value& params) {
        return handle_buffer_arm(params);
    });
    dispatcher_.add("buffer.disarm", [this](const boost::json::value& params) {
        return handle_buffer_disarm(params);
    });
    dispatcher_.add("buffer.save", [this](const boost::json::value& params) {
        return handle_buffer_save(params);
    });
    add_start("recording.start", [this](const boost::json::value& params) {
        return handle_recording_start(params);
    });
    dispatcher_.add("recording.stop", [this](const boost::json::value& params) {
        return handle_recording_stop(params);
    });
    // started once everything it uses exists
    thread_ = std::jthread{[this](std::stop_token stop) { run(stop); }};
}

// the params are copied, as the message is gone by the time the command runs
void Translator::add_start(std::string method, CommandHandler handler)
{
    dispatcher_.add_async(std::move(method), [this, handler = std::move(handler)](const boost::json::value& params,
                                                                                  Responder responder) {
        run_later([this, handler, params, responder] {
            if (events_ != nullptr) {
                events_->hold_from_start();
            }
            responder.answer([&] { return handler(params); });
            if (events_ != nullptr) {
                events_->release();
            }
        });
    });
}

// hands the work to the thread
void Translator::run_later(std::function<void()> work)
{
    {
        const std::lock_guard lock{mutex_};
        queue_.push_back(std::move(work));
    }
    wake_.notify_all();
}

// the lock is not held while work runs. queued work is dropped on stop: its clients are gone
void Translator::run(std::stop_token stop)
{
    std::unique_lock lock{mutex_};
    while (wake_.wait(lock, stop, [this] { return !queue_.empty(); }) && !stop.stop_requested()) {
        const std::function<void()> work = std::move(queue_.front());
        queue_.pop_front();
        lock.unlock();
        work();
        lock.lock();
    }
}

// the dispatcher handles parsing, validation and errors
void Translator::handle(std::string_view message, std::function<void(std::string)> reply) const
{
    dispatcher_.handle(message, std::move(reply));
}

// health check, answers without touching the engine; takes no params
boost::json::value Translator::handle_ping(const boost::json::value& /*params*/)
{
    return "pong";
}

// the shutdown only starts here; the reply is queued before any client is closed, so it arrives
boost::json::value Translator::handle_shutdown(const boost::json::value& /*params*/)
{
    request_shutdown_();
    return nullptr;
}

// the engine's snapshot with each state by name
boost::json::value Translator::handle_status(const boost::json::value& /*params*/)
{
    const core::EngineStatus status = engine_.status();
    boost::json::object result{{"buffer", output_state_name(status.buffer)},
                               {"recording", output_state_name(status.recording)},
                               {"saving_clip", status.saving_clip},
                               {"monitor", nullptr},
                               {"monitor_stand_in", status.monitor_stand_in},
                               {"desktop_audio", status.desktop_audio},
                               {"microphone", status.microphone},
                               {"desktop_audio_stand_in", status.desktop_audio_stand_in},
                               {"microphone_stand_in", status.microphone_stand_in}};
    if (!status.monitor.empty()) {
        result["monitor"] = status.monitor;
    }
    return result;
}

// each monitor with what a person needs to tell them apart
boost::json::value Translator::handle_monitor_list(const boost::json::value& /*params*/)
{
    boost::json::array monitors;
    for (const core::Monitor& monitor : engine_.monitors()) {
        monitors.push_back({{"id", monitor.id},
                            {"name", monitor.name},
                            {"width", monitor.width},
                            {"height", monitor.height},
                            {"primary", monitor.primary},
                            {"captured", monitor.captured}});
    }
    return monitors;
}

// the switch happens even if the choice can't be remembered, and the reply says which it was
boost::json::value Translator::handle_monitor_select(const boost::json::value& params)
{
    const boost::json::object* fields = params.if_object();
    const boost::json::value* id = fields != nullptr ? fields->if_contains("id") : nullptr;
    if (id == nullptr || !id->is_string() || id->get_string().empty()) {
        throw CommandError{kInvalidParams, "params must be {\"id\": \"<monitor id>\"}"};
    }
    const std::string chosen{id->get_string()};
    // no output starts here, so the start_failed code is never used
    run_engine_call(kInternalError, [&] {
        engine_.select_monitor(chosen);
        return boost::json::value{nullptr};
    });
    if (remember_monitor_) {
        try {
            remember_monitor_(chosen);
        } catch (const std::exception& error) {
            return {{"saved", false}, {"problem", error.what()}};
        }
    }
    return {{"saved", true}};
}

// each device with what a person needs to tell them apart
boost::json::value Translator::handle_audio_list(const boost::json::value& params)
{
    boost::json::array devices;
    for (const core::AudioDevice& device : engine_.audio_devices(audio_kind_param(params))) {
        devices.push_back({{"id", device.id},
                           {"name", device.name},
                           {"default", device.is_default},
                           {"captured", device.captured}});
    }
    return devices;
}

// like monitor.select; the id may be "default", or empty for none
boost::json::value Translator::handle_audio_select(const boost::json::value& params)
{
    const core::AudioKind kind = audio_kind_param(params);
    const boost::json::value* id = params.as_object().if_contains("id");
    if (id == nullptr || !id->is_string()) {
        throw CommandError{kInvalidParams, "params must be {\"kind\": \"<kind>\", \"id\": \"<device id>\"}"};
    }
    const std::string chosen{id->get_string()};
    // no output starts here, so the start_failed code is never used
    run_engine_call(kInternalError, [&] {
        engine_.select_audio_device(kind, chosen);
        return boost::json::value{nullptr};
    });
    if (remember_audio_) {
        try {
            remember_audio_(kind, chosen);
        } catch (const std::exception& error) {
            return {{"saved", false}, {"problem", error.what()}};
        }
    }
    return {{"saved", true}};
}

// arming may take a moment while the encoders start
boost::json::value Translator::handle_buffer_arm(const boost::json::value& /*params*/)
{
    return run_engine_call(kBufferStartFailed, [this] {
        engine_.arm_buffer();
        return boost::json::value{nullptr};
    });
}

// the outcome arrives later as buffer.stopped
boost::json::value Translator::handle_buffer_disarm(const boost::json::value& /*params*/)
{
    return run_engine_call(kBufferStartFailed, [this] {
        engine_.disarm_buffer();
        return boost::json::value{nullptr};
    });
}

// the outcome arrives later as clip.saved or clip.save_failed
boost::json::value Translator::handle_buffer_save(const boost::json::value& /*params*/)
{
    return run_engine_call(kBufferStartFailed, [this] {
        engine_.save_clip();
        return boost::json::value{nullptr};
    });
}

// the reply names the file being written
boost::json::value Translator::handle_recording_start(const boost::json::value& /*params*/)
{
    return run_engine_call(kRecordingStartFailed, [this] {
        const core::RecordingInfo recording = engine_.start_recording();
        return boost::json::value{{"path", path_text(recording.path)}};
    });
}

// the outcome arrives later as recording.stopped
boost::json::value Translator::handle_recording_stop(const boost::json::value& /*params*/)
{
    return run_engine_call(kRecordingStartFailed, [this] {
        engine_.stop_recording();
        return boost::json::value{nullptr};
    });
}

} // namespace sentiment::ipc

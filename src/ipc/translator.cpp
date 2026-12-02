// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/translator.hpp"

#include "ipc/wire_format.hpp"

#include <boost/json.hpp>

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
        }
        throw CommandError{code, error.what()};
    }
}

} // namespace

// registers every engine command with the dispatcher
Translator::Translator(core::Engine& engine, std::function<void()> request_shutdown)
    : engine_{engine}
    , request_shutdown_{std::move(request_shutdown)}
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
    dispatcher_.add("buffer.arm", [this](const boost::json::value& params) {
        return handle_buffer_arm(params);
    });
    dispatcher_.add("buffer.disarm", [this](const boost::json::value& params) {
        return handle_buffer_disarm(params);
    });
    dispatcher_.add("buffer.save", [this](const boost::json::value& params) {
        return handle_buffer_save(params);
    });
    dispatcher_.add("recording.start", [this](const boost::json::value& params) {
        return handle_recording_start(params);
    });
    dispatcher_.add("recording.stop", [this](const boost::json::value& params) {
        return handle_recording_stop(params);
    });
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
    return {{"buffer", output_state_name(status.buffer)},
            {"recording", output_state_name(status.recording)},
            {"saving_clip", status.saving_clip}};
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

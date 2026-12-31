// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/translator.hpp"

#include "ipc/wire_format.hpp"

#include <boost/json.hpp>

#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <system_error>
#include <utility>

namespace sentiment::ipc {

namespace {

// how often a shutdown looks whether the clip it waits for is done
constexpr std::chrono::milliseconds kClipCheckDelay{20};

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
        case core::EngineErrc::unknown_window:
            code = kUnknownWindow;
            break;
        case core::EngineErrc::in_standby:
            code = kInStandby;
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

// a whole number of the params, between min and max; fallback if it is left out
std::int64_t number_param(const boost::json::value& params, std::string_view name, std::int64_t fallback,
                          std::int64_t min, std::int64_t max)
{
    if (params.is_null()) {
        return fallback;
    }
    const boost::json::object* fields = params.if_object();
    const boost::json::value* number = fields != nullptr ? fields->if_contains(name) : nullptr;
    if (fields != nullptr && number == nullptr) {
        return fallback;
    }
    if (number == nullptr || !number->is_int64() || number->get_int64() < min || number->get_int64() > max) {
        throw CommandError{kInvalidParams, "\"" + std::string{name} + "\" must be a whole number from " +
                                               std::to_string(min) + " to " + std::to_string(max)};
    }
    return number->get_int64();
}

// the text in this field of the target, or empty if it is left out or isn't text
std::string target_text(const boost::json::object& target, std::string_view name)
{
    const boost::json::value* value = target.if_contains(name);
    return value != nullptr && value->is_string() ? std::string{value->get_string()} : std::string{};
}

// the window a target of the kind describes. its handle comes as text, as a JSON number can't hold
// every handle in all languages
core::CaptureTarget window_target(core::CaptureTarget::Kind kind, const boost::json::object& target)
{
    core::CaptureTarget result{.kind = kind, .name = target_text(target, "name")};
    const std::string window = target_text(target, "window");
    const auto [end, error] = std::from_chars(window.data(), window.data() + window.size(), result.window);
    const boost::json::value* pid = target.if_contains("pid");
    if (error != std::errc{} || end != window.data() + window.size() || result.window == 0 || pid == nullptr ||
        !pid->is_int64() || pid->get_int64() <= 0 || pid->get_int64() > std::numeric_limits<std::uint32_t>::max()) {
        throw CommandError{kInvalidParams, "a game or window needs its \"pid\" as a number and its \"window\" handle "
                                           "as a decimal number in a string"};
    }
    result.process_id = static_cast<std::uint32_t>(pid->get_int64());
    return result;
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
                       EventPublisher* events, std::function<core::AppliedSettings()> apply_settings,
                       std::chrono::milliseconds longest_clip_wait)
    : engine_{engine}
    , request_shutdown_{std::move(request_shutdown)}
    , remember_monitor_{std::move(remember_monitor)}
    , remember_audio_{std::move(remember_audio)}
    , events_{events}
    , apply_settings_{std::move(apply_settings)}
    , longest_clip_wait_{longest_clip_wait}
{
    dispatcher_.add("engine.ping", [this](const boost::json::value& params) {
        return handle_ping(params);
    });
    dispatcher_.add_async("engine.shutdown", [this](const boost::json::value&, Responder responder) {
        handle_shutdown(responder);
    });
    dispatcher_.add("engine.status", [this](const boost::json::value& params) {
        return handle_status(params);
    });
    dispatcher_.add("monitor.list", [this](const boost::json::value& params) {
        return handle_monitor_list(params);
    });
    add_switch("monitor.select", [this](const boost::json::value& params) {
        return handle_monitor_select(params);
    });
    add_switch("capture.set_target", [this](const boost::json::value& params) {
        return handle_capture_set_target(params);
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
    // reads files, so it keeps nobody waiting either
    dispatcher_.add_async("clip.list", [this](const boost::json::value& params, Responder responder) {
        run_later([this, params, responder](std::stop_token) {
            responder.answer([&] { return handle_clip_list(params); });
        });
    });
    add_start("recording.start", [this](const boost::json::value& params) {
        return handle_recording_start(params);
    }, &recordings_starting_);
    dispatcher_.add("recording.stop", [this](const boost::json::value& params) {
        return handle_recording_stop(params);
    });
    if (apply_settings_) {
        dispatcher_.add_async("settings.apply", [this](const boost::json::value&, Responder responder) {
            handle_settings_apply(responder);
        });
    }
    // started once everything it uses exists
    thread_ = std::jthread{[this](std::stop_token stop) { run(stop); }};
}

// the params are copied, as the message is gone by the time the command runs
void Translator::add_start(std::string method, CommandHandler handler, std::atomic<int>* starting)
{
    dispatcher_.add_async(std::move(method), [this, handler = std::move(handler),
                                              starting](const boost::json::value& params, Responder responder) {
        refuse_while_shutting_down();
        if (starting != nullptr) {
            ++*starting;
        }
        run_later([this, handler, params, responder, starting](std::stop_token) {
            if (events_ != nullptr) {
                events_->hold_from_start();
            }
            responder.answer([&] {
                // counted until the call is over, also when it throws, and before the reply: a
                // client may ask for a shutdown as soon as it reads that the start failed
                const std::shared_ptr<void> counted{nullptr, [starting](void*) {
                                                        if (starting != nullptr) {
                                                            --*starting;
                                                        }
                                                    }};
                return handler(params);
            });
            if (events_ != nullptr) {
                events_->release();
            }
        });
    });
}

// every event waits, as standby stops outputs too
void Translator::add_switch(std::string method, CommandHandler handler)
{
    dispatcher_.add_async(std::move(method), [this, handler = std::move(handler)](const boost::json::value& params,
                                                                                  Responder responder) {
        refuse_while_shutting_down();
        run_later([this, handler, params, responder](std::stop_token) {
            if (events_ != nullptr) {
                events_->hold();
            }
            responder.answer([&] { return handler(params); });
            if (events_ != nullptr) {
                events_->release();
            }
        });
    });
}

// hands the work to the thread
void Translator::run_later(std::function<void(std::stop_token)> work)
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
        const std::function<void(std::stop_token)> work = std::move(queue_.front());
        queue_.pop_front();
        lock.unlock();
        work(stop);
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

// replied to before the wait is queued, so the reply is sent before any client is closed. a
// recording that is stopping is no reason to refuse: the engine closes its file before it exits
void Translator::handle_shutdown(const Responder& responder)
{
    // asked in this order: a start leaves the count only once the status shows the recording
    if (recordings_starting_ > 0 || engine_.status().recording == core::OutputState::active) {
        throw CommandError{kEngineBusy, "a recording is running; stop it first"};
    }
    const bool first = !shutting_down_.exchange(true);
    responder.result(nullptr);
    if (first) {
        run_later([this](std::stop_token stop) {
            if (wait_for_clip(stop)) {
                request_shutdown_();
            }
        });
    }
}

// a clip can be late for longer than anyone wants to wait for a shutdown. asked in this order: the
// status shows a save until the event that announces it was handled
bool Translator::wait_for_clip(std::stop_token stop) const
{
    std::mutex mutex;
    std::condition_variable_any never;
    std::unique_lock lock{mutex};
    const auto give_up = std::chrono::steady_clock::now() + longest_clip_wait_;
    while (std::chrono::steady_clock::now() < give_up &&
           (engine_.status().saving_clip || (events_ != nullptr && events_->clip_outcome_pending()))) {
        never.wait_for(lock, stop, kClipCheckDelay, [] { return false; });
        if (stop.stop_requested()) {
            return false;
        }
    }
    return true;
}

// the same code as a refused shutdown: in both the engine is busy with something it won't drop
void Translator::refuse_while_shutting_down() const
{
    if (shutting_down_) {
        throw CommandError{kEngineBusy, "the engine is shutting down"};
    }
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
                               {"microphone_stand_in", status.microphone_stand_in},
                               {"target", capture_target_json(status.target)},
                               {"buffer_waiting", status.buffer_waiting},
                               {"encoder_behind", status.encoder_behind.has_value()},
                               {"encoder_behind_cause", nullptr}};
    if (!status.monitor.empty()) {
        result["monitor"] = status.monitor;
    }
    if (status.encoder_behind) {
        result["encoder_behind_cause"] = encoder_behind_cause_name(*status.encoder_behind);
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
    run_engine_call(kBufferStartFailed, [&] {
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

// a screen is selected before the window goes, so a refused one changes nothing. it isn't remembered
// for the next start, as monitor.select does that
boost::json::value Translator::handle_capture_set_target(const boost::json::value& params)
{
    const boost::json::object* fields = params.if_object();
    const boost::json::value* value = fields != nullptr ? fields->if_contains("target") : nullptr;
    const boost::json::object* target = value != nullptr ? value->if_object() : nullptr;
    if (value == nullptr || (target == nullptr && !value->is_null())) {
        throw CommandError{kInvalidParams, "params must be {\"target\": {...}} or {\"target\": null}"};
    }
    std::optional<core::CaptureTarget> window;
    std::string monitor;
    if (target != nullptr) {
        const std::string kind = target_text(*target, "kind");
        if (kind == "game") {
            window = window_target(core::CaptureTarget::Kind::game, *target);
        } else if (kind == "window") {
            window = window_target(core::CaptureTarget::Kind::window, *target);
        } else if (kind == "screen") {
            monitor = target_text(*target, "monitor");
            if (monitor.empty()) {
                throw CommandError{kInvalidParams, "a screen needs its \"monitor\" id"};
            }
        } else if (kind == "standby") {
            window = core::CaptureTarget{.kind = core::CaptureTarget::Kind::standby};
        } else {
            throw CommandError{kInvalidParams,
                               "\"kind\" must be \"game\", \"window\", \"screen\" or \"standby\""};
        }
    }
    return run_engine_call(kBufferStartFailed, [&] {
        if (!monitor.empty()) {
            engine_.select_monitor(monitor);
        }
        engine_.set_capture_target(window);
        return boost::json::value{nullptr};
    });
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
    refuse_while_shutting_down();
    return run_engine_call(kBufferStartFailed, [this] {
        engine_.save_clip();
        return boost::json::value{nullptr};
    });
}

// each clip with what an app shows about it
boost::json::value Translator::handle_clip_list(const boost::json::value& params)
{
    const std::int64_t limit = number_param(params, "limit", kDefaultClipLimit, 1, kMaxClipLimit);
    const std::int64_t offset = number_param(params, "offset", 0, 0, std::numeric_limits<std::int32_t>::max());
    const core::ClipPage page = engine_.clips(static_cast<std::size_t>(limit), static_cast<std::size_t>(offset));
    boost::json::array clips;
    for (const core::SavedClip& clip : page.clips) {
        clips.push_back({{"path", path_text(clip.path)},
                         {"duration_ms", clip.duration.count()},
                         {"date", time_text(clip.saved_at)}});
    }
    return {{"clips", std::move(clips)}, {"total", page.total}};
}

// the outcome is sent to every client, as the settings are everyone's
void Translator::handle_settings_apply(const Responder& responder)
{
    refuse_while_shutting_down();
    run_later([this, responder](std::stop_token) {
        core::AppliedSettings settings;
        if (events_ != nullptr) {
            events_->hold();
        }
        responder.answer([&]() -> boost::json::value {
            try {
                settings = apply_settings_();
            } catch (const std::exception& error) {
                throw CommandError{kSettingsUnusable, error.what()};
            }
            return applied_settings_json(settings);
        });
        if (events_ != nullptr) {
            events_->release();
            if (!settings.empty()) {
                events_->on_settings_applied(settings);
            }
        }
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

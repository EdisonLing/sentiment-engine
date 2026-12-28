// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/wire_format.hpp"

#include <boost/json.hpp>

#include <format>
#include <utility>

namespace sentiment::ipc {

// the file system's text is UTF-16, so the conversion goes through u8string
std::string path_text(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return std::string{reinterpret_cast<const char*>(text.data()), text.size()};
}

// one name per reason; a value outside the enum reads as unknown
std::string_view stop_reason_name(core::StopReason reason)
{
    switch (reason) {
    case core::StopReason::requested:
        return "requested";
    case core::StopReason::bad_path:
        return "bad_path";
    case core::StopReason::disk_full:
        return "disk_full";
    case core::StopReason::encoder_failed:
        return "encoder_failed";
    case core::StopReason::unsupported:
        return "unsupported";
    case core::StopReason::timed_out:
        return "timed_out";
    case core::StopReason::unknown:
        return "unknown";
    }
    return "unknown";
}

// the two names docs/protocol.md lists
std::string_view encoder_behind_cause_name(core::EncoderBehindCause cause)
{
    return cause == core::EncoderBehindCause::pc_busy ? "pc_busy" : "settings_too_high";
}

// one name per failure; a value outside the enum reads as write_failed. the two causes of an encoder
// that is behind share the name that older clients know
std::string_view save_failure_name(core::SaveFailure failure)
{
    switch (failure) {
    case core::SaveFailure::write_failed:
        return "write_failed";
    case core::SaveFailure::timed_out:
        return "timed_out";
    case core::SaveFailure::encoder_behind:
    case core::SaveFailure::pc_busy:
        return "encoder_behind";
    }
    return "write_failed";
}

// one name per state; a value outside the enum reads as stopped
std::string_view output_state_name(core::OutputState state)
{
    switch (state) {
    case core::OutputState::stopped:
        return "stopped";
    case core::OutputState::active:
        return "active";
    case core::OutputState::stopping:
        return "stopping";
    }
    return "stopped";
}

// the two names docs/protocol.md lists
std::string_view audio_kind_name(core::AudioKind kind)
{
    return kind == core::AudioKind::desktop ? "desktop" : "microphone";
}

// the fields capture.set_target takes, with the handle as text again
boost::json::value capture_target_json(const std::optional<core::CaptureTarget>& target)
{
    if (!target) {
        return nullptr;
    }
    if (target->kind == core::CaptureTarget::Kind::standby) {
        return {{"kind", "standby"}};
    }
    return {{"kind", target->kind == core::CaptureTarget::Kind::game ? "game" : "window"},
            {"name", target->name},
            {"pid", target->process_id},
            {"window", std::to_string(target->window)}};
}

// whole seconds, so no fraction is printed
std::string time_text(std::chrono::system_clock::time_point time)
{
    return std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::floor<std::chrono::seconds>(time));
}

// a problem of no setting has null for its key
boost::json::object applied_settings_json(const core::AppliedSettings& settings)
{
    boost::json::array problems;
    for (const core::SettingProblem& problem : settings.problems) {
        boost::json::value key;
        if (!problem.key.empty()) {
            key = problem.key;
        }
        problems.push_back({{"key", std::move(key)}, {"problem", problem.problem}});
    }
    return {{"applied", boost::json::value_from(settings.applied)},
            {"waiting", boost::json::value_from(settings.waiting)},
            {"needs_restart", boost::json::value_from(settings.needs_restart)},
            {"problems", std::move(problems)},
            {"buffer_restarted", settings.buffer_restarted}};
}

// a request without an id, which JSON-RPC defines as a notification
std::string notification(std::string_view method, boost::json::object params)
{
    boost::json::object message;
    message["jsonrpc"] = "2.0";
    message["method"] = method;
    message["params"] = std::move(params);
    return boost::json::serialize(message);
}

} // namespace sentiment::ipc

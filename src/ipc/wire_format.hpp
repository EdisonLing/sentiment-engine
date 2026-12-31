// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/applied_settings.hpp"
#include "core/engine_types.hpp"

#include <boost/json/value.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace sentiment::ipc {

// how engine values look on the wire, as docs/protocol.md describes them

// a path as UTF-8 text
std::string path_text(const std::filesystem::path& path);

// the name of a stop reason, e.g. "encoder_failed"
std::string_view stop_reason_name(core::StopReason reason);

// why the encoder is behind: "settings_too_high" or "pc_busy"
std::string_view encoder_behind_cause_name(core::EncoderBehindCause cause);

// the name of a clip save failure, e.g. "write_failed"
std::string_view save_failure_name(core::SaveFailure failure);

// the name of an output state: "stopped", "active" or "stopping"
std::string_view output_state_name(core::OutputState state);

// the name of a kind of audio: "desktop" or "microphone"
std::string_view audio_kind_name(core::AudioKind kind);

// what is captured in place of the monitor, null for the monitor itself
boost::json::value capture_target_json(const std::optional<core::CaptureTarget>& target);

// a time as ISO 8601 text in UTC, to the second: "2026-12-23T22:37:40Z"
std::string time_text(std::chrono::system_clock::time_point time);

// what became of changed settings, as settings.apply and settings.applied tell it
boost::json::object applied_settings_json(const core::AppliedSettings& settings);

// a JSON-RPC notification with these params, as the text sent to clients
std::string notification(std::string_view method, boost::json::object params);

} // namespace sentiment::ipc

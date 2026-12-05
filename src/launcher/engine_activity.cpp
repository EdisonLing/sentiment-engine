// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/engine_activity.hpp"

#include <boost/json.hpp>

#include <string_view>

namespace json = boost::json;

namespace sentiment::launcher {

namespace {

// the text under a key of an object, or an empty view if it is missing or not text
std::string_view text_of(const json::value& object, std::string_view key)
{
    const json::object* fields = object.if_object();
    const json::value* value = fields != nullptr ? fields->if_contains(key) : nullptr;
    const json::string* text = value != nullptr ? value->if_string() : nullptr;
    return text != nullptr ? std::string_view{text->data(), text->size()} : std::string_view{};
}

// whether the object has true under the key
bool flag_of(const json::value& object, std::string_view key)
{
    const json::object* fields = object.if_object();
    const json::value* value = fields != nullptr ? fields->if_contains(key) : nullptr;
    return value != nullptr && value->is_bool() && value->get_bool();
}

// the text under a key, or nothing if it is missing or not text; unlike text_of it tells an empty
// text apart
std::optional<std::string> optional_text_of(const json::value& object, std::string_view key)
{
    const json::object* fields = object.if_object();
    const json::value* value = fields != nullptr ? fields->if_contains(key) : nullptr;
    const json::string* text = value != nullptr ? value->if_string() : nullptr;
    return text != nullptr ? std::optional<std::string>{std::string{text->data(), text->size()}} : std::nullopt;
}

} // namespace

// read defensively, as it comes from outside
void EngineActivity::on_connected(const json::value& status)
{
    const std::lock_guard lock{mutex_};
    activity_ = Activity{true, text_of(status, "buffer") == "active", text_of(status, "recording") == "active",
                         std::string{text_of(status, "monitor")}};
    activity_.monitor_stand_in = flag_of(status, "monitor_stand_in");
    activity_.desktop_audio = optional_text_of(status, "desktop_audio");
    activity_.microphone = optional_text_of(status, "microphone");
    activity_.desktop_audio_stand_in = flag_of(status, "desktop_audio_stand_in");
    activity_.microphone_stand_in = flag_of(status, "microphone_stand_in");
}

// forgets everything, so nothing stale is shown for the next engine
void EngineActivity::on_disconnected()
{
    const std::lock_guard lock{mutex_};
    activity_ = Activity{};
}

// an event still queued from an engine that is gone changes nothing
void EngineActivity::on_event(const json::value& notification)
{
    const std::lock_guard lock{mutex_};
    if (!activity_.connected) {
        return;
    }
    const std::string_view method = text_of(notification, "method");
    if (method == "buffer.armed") {
        activity_.clipping = true;
    } else if (method == "buffer.stopped") {
        activity_.clipping = false;
    } else if (method == "recording.started") {
        activity_.recording = true;
    } else if (method == "recording.stopped") {
        activity_.recording = false;
    } else if (method == "audio.changed") {
        const json::value* params = notification.as_object().if_contains("params");
        if (params != nullptr) {
            const std::string_view kind = text_of(*params, "kind");
            if (kind == "desktop") {
                activity_.desktop_audio = optional_text_of(*params, "id");
                activity_.desktop_audio_stand_in = false;
            } else if (kind == "microphone") {
                activity_.microphone = optional_text_of(*params, "id");
                activity_.microphone_stand_in = false;
            }
        }
    } else if (method == "monitor.changed") {
        const json::value* params = notification.as_object().if_contains("params");
        if (params != nullptr) {
            activity_.monitor = std::string{text_of(*params, "id")};
            activity_.monitor_stand_in = false;
        }
    }
}

// a copy, so the reader holds no lock
Activity EngineActivity::current() const
{
    const std::lock_guard lock{mutex_};
    return activity_;
}

} // namespace sentiment::launcher

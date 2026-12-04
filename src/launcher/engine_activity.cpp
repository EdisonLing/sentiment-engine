// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/engine_activity.hpp"

#include <boost/json.hpp>

#include <string_view>

namespace json = boost::json;

namespace sentiment::launcher {

namespace {

// whether the object has this text under the key
bool has_text(const json::value& object, std::string_view key, std::string_view expected)
{
    const json::object* fields = object.if_object();
    const json::value* value = fields != nullptr ? fields->if_contains(key) : nullptr;
    const json::string* text = value != nullptr ? value->if_string() : nullptr;
    return text != nullptr && std::string_view{text->data(), text->size()} == expected;
}

} // namespace

// read defensively, as it comes from outside
void EngineActivity::on_connected(const json::value& status)
{
    const std::lock_guard lock{mutex_};
    activity_ = Activity{true, has_text(status, "buffer", "active"), has_text(status, "recording", "active")};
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
    if (has_text(notification, "method", "buffer.armed")) {
        activity_.clipping = true;
    } else if (has_text(notification, "method", "buffer.stopped")) {
        activity_.clipping = false;
    } else if (has_text(notification, "method", "recording.started")) {
        activity_.recording = true;
    } else if (has_text(notification, "method", "recording.stopped")) {
        activity_.recording = false;
    }
}

// a copy, so the reader holds no lock
Activity EngineActivity::current() const
{
    const std::lock_guard lock{mutex_};
    return activity_;
}

} // namespace sentiment::launcher

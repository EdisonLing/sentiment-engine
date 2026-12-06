// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/overlay_state.hpp"

#include <boost/json.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace json = boost::json;

namespace sentiment::overlay {

namespace {

// the text value of a key in an object, or an empty view if it is missing or not text
std::string_view text_of(const json::value& object, std::string_view key)
{
    if (const json::object* fields = object.if_object()) {
        if (const json::value* value = fields->if_contains(key)) {
            if (const json::string* text = value->if_string()) {
                return std::string_view{text->data(), text->size()};
            }
        }
    }
    return {};
}

// the whole number value of a key in an object, or 0 if it is missing or not a whole number
std::int64_t number_of(const json::value& object, std::string_view key)
{
    if (const json::object* fields = object.if_object()) {
        if (const json::value* value = fields->if_contains(key)) {
            if (value->is_int64()) {
                return value->as_int64();
            }
        }
    }
    return 0;
}

// what a stop reason means to the person looking at the screen
std::string reason_text(std::string_view reason)
{
    if (reason == "bad_path") {
        return "the output folder can't be used";
    }
    if (reason == "disk_full") {
        return "the disk is full";
    }
    if (reason == "encoder_failed") {
        return "the encoder failed";
    }
    if (reason == "unsupported") {
        return "not supported on this PC";
    }
    if (reason == "timed_out") {
        return "it took too long to stop";
    }
    return "unknown reason";
}

} // namespace

// keeps the choice about the permanent mark
OverlayState::OverlayState(bool show_idle_dot)
    : show_idle_dot_{show_idle_dot}
{
}

// the status says what is already running; it is read defensively, as it comes from outside
void OverlayState::on_connected(const json::value& status)
{
    connected_ = true;
    buffer_armed_ = text_of(status, "buffer") == "active";
    clipping_started_ = buffer_armed_;
    recording_ = text_of(status, "recording") == "active";
    const json::value* saving = status.is_object() ? status.as_object().if_contains("saving_clip") : nullptr;
    saving_ = saving != nullptr && saving->is_bool() && saving->as_bool();
    // null or missing (an older engine) leaves it empty
    monitor_ = std::string{text_of(status, "monitor")};
    notice_.reset();
}

// forgets everything, so a stale mark isn't left on the screen for an engine that is gone
void OverlayState::on_disconnected()
{
    engine_left_ = engine_left_ || connected_;
    connected_ = false;
    buffer_armed_ = false;
    recording_ = false;
    saving_ = false;
    clipping_started_ = false;
    monitor_.clear();
    notice_.reset();
}

// one branch per event the overlay shows; the rest is ignored
void OverlayState::on_event(const json::value& notification, Clock::time_point now)
{
    const std::string_view method = text_of(notification, "method");
    const json::value* params = notification.is_object() ? notification.as_object().if_contains("params") : nullptr;
    const json::value empty;
    const json::value& values = params != nullptr ? *params : empty;

    if (method == "monitor.changed") {
        monitor_ = std::string{text_of(values, "id")};
    } else if (method == "buffer.armed") {
        clipping_started_ = clipping_started_ || !buffer_armed_;
        buffer_armed_ = true;
    } else if (method == "buffer.stopped") {
        buffer_armed_ = false;
        const std::string_view reason = text_of(values, "reason");
        if (reason != "requested") {
            show_notice("Replay buffer stopped: " + reason_text(reason), true, now);
        }
    } else if (method == "recording.started") {
        recording_ = true;
    } else if (method == "recording.stopped") {
        recording_ = false;
        const std::string_view reason = text_of(values, "reason");
        if (reason == "requested") {
            show_notice("Recording saved", false, now);
        } else {
            show_notice("Recording stopped: " + reason_text(reason), true, now);
        }
    } else if (method == "clip.saving") {
        saving_ = true;
        // an older notice, such as the last "Clip saved", would hide this one
        notice_.reset();
    } else if (method == "clip.saved") {
        saving_ = false;
        const std::int64_t seconds = (number_of(values, "duration_ms") + 500) / 1000;
        show_notice(seconds > 0 ? "Clip saved (" + std::to_string(seconds) + " s)" : "Clip saved", false, now);
    } else if (method == "clip.save_failed") {
        saving_ = false;
        show_notice("Clip could not be saved", true, now);
    }
}

// read once, like the start
bool OverlayState::take_engine_left()
{
    return std::exchange(engine_left_, false);
}

// read once, so one start plays one animation
bool OverlayState::take_clipping_started()
{
    return std::exchange(clipping_started_, false);
}

// nothing at all while the engine is away; a notice until its time is up, the saving one until the
// save ends
Badge OverlayState::badge(Clock::time_point now) const
{
    Badge badge;
    if (!connected_) {
        return badge;
    }
    if (recording_) {
        badge.dot = Dot::recording;
    } else if (show_idle_dot_) {
        badge.dot = buffer_armed_ ? Dot::armed : Dot::paused;
    }
    if (badge.dot == Dot::recording) {
        badge.dot_lit = now.time_since_epoch() % kDotBlinkPeriod < kDotBlinkPeriod / 2;
    }
    if (notice_ && now < notice_until_) {
        badge.notice = notice_;
    } else if (saving_) {
        // no time limit: the engine ends every save with one event
        badge.notice = Notice{"Saving clip...", false};
    }
    return badge;
}

// a newer notice replaces the one on the screen
void OverlayState::show_notice(std::string text, bool failure, Clock::time_point now)
{
    notice_ = Notice{std::move(text), failure};
    notice_until_ = now + (failure ? kFailureNoticeDuration : kSuccessNoticeDuration);
}

} // namespace sentiment::overlay

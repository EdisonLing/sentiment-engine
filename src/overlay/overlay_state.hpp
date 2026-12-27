// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/json/value.hpp>

#include <chrono>
#include <optional>
#include <string>

namespace sentiment::overlay {

using Clock = std::chrono::steady_clock;

// how long a notice stays on the screen: a failure stays longer, since it asks the user to act
inline constexpr std::chrono::seconds kSuccessNoticeDuration{4};
inline constexpr std::chrono::seconds kFailureNoticeDuration{8};

// the dot flashes while recording so it is noticed: lit for the first half of each period, dark for the second
inline constexpr std::chrono::milliseconds kDotBlinkPeriod{1000};

// what the small indicator in the corner shows
enum class Dot {
    // nothing: the engine isn't running
    none,
    // the engine is running but neither the buffer nor a recording is, so nothing can be clipped
    paused,
    // the replay buffer is armed and a clip can be saved
    armed,
    // a recording is running
    recording,
};

// a short message that appears next to the indicator for a few seconds
struct Notice {
    std::string text;
    // a failure is drawn in another colour than good news
    bool failure = false;

    bool operator==(const Notice&) const = default;
};

// everything the overlay draws at one moment
struct Badge {
    Dot dot = Dot::none;
    std::optional<Notice> notice;
    // false in the dark half of a flash; the dot keeps its place, so a notice doesn't move
    bool dot_lit = true;

    bool operator==(const Badge&) const = default;
};

// what the overlay knows about the engine, built from its status and the events it pushes, and
// what to draw from that. it holds no window and reads no clock itself: the caller passes the
// time, so the rules are tested without waiting
class OverlayState {
public:
    // show_idle_dot false draws the indicator only while recording (and for notices), for people
    // who don't want a permanent mark on the screen
    explicit OverlayState(bool show_idle_dot = true);

    // the engine was reached; status is the result of engine.status, which says what is already
    // running
    void on_connected(const boost::json::value& status);

    // the engine went away; nothing is drawn until it is back
    void on_disconnected();

    // applies one notification pushed by the engine (clip.saved, buffer.stopped and so on); one
    // that is not understood is ignored, so a newer engine's events never break an older overlay
    void on_event(const boost::json::value& notification, Clock::time_point now);

    // the id of the monitor the engine captures; empty if it hasn't said
    const std::string& captured_monitor() const { return monitor_; }

    // true once each time an engine is reached, clipping or paused. pausing and resuming don't
    // count: the dot shows those
    bool take_engine_reached();

    // true once each time an engine that was reached has gone
    bool take_engine_left();

    // whether an engine is reached
    bool connected() const { return connected_; }

    // what to draw at this moment
    Badge badge(Clock::time_point now) const;

private:
    // shows the notice until its time is up
    void show_notice(std::string text, bool failure, Clock::time_point now);

    bool show_idle_dot_;
    bool connected_ = false;
    bool buffer_armed_ = false;
    bool recording_ = false;
    bool engine_reached_ = false;
    bool engine_left_ = false;
    // a clip save was accepted and hasn't ended
    bool saving_ = false;
    std::string monitor_;
    std::optional<Notice> notice_;
    Clock::time_point notice_until_{};
};

} // namespace sentiment::overlay

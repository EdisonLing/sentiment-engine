// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/target_capture.hpp"

#include "core/engine_error.hpp"
#include "obs/libobs_output.hpp"

#include <obs.h>

#include <chrono>
#include <exception>
#include <utility>

namespace sentiment::obs {

namespace {

// how often the window is looked at: often enough that little else is seen when a program leaves
// the full screen, and a look costs next to nothing
constexpr std::chrono::milliseconds kLookDelay{100};

// what the log says about each view
const char* describe(View view)
{
    switch (view) {
    case View::window:
        return "its window";
    case View::window_over_monitor:
        return "the monitor until its window has a picture";
    case View::windows_monitor:
        return "the monitor it has to itself";
    }
    return "";
}

} // namespace

// the thread waits until there is a target
TargetCapture::TargetCapture(std::shared_ptr<CapturePipeline> pipeline)
    : pipeline_{std::move(pipeline)}
    , thread_{[this](std::stop_token stop) { run(stop); }}
{
}

// the first look is made here, so the switch has happened when this returns
void TargetCapture::capture(const std::optional<core::CaptureTarget>& target)
{
    const std::lock_guard lock{mutex_};
    if (!target) {
        if (watched_ || standby_) {
            // the sound first, as it may fail and then standby goes on
            pipeline_->sources.set_sound(true);
            standby_ = false;
            watched_.reset();
            pipeline_->sources.set_target_process(0);
            pipeline_->sources.set_picture({});
            blog(LOG_INFO, "capturing the monitor again");
        }
        return;
    }
    if (target->kind == core::CaptureTarget::Kind::standby) {
        enter_standby();
        return;
    }
    if (watched_ && watched_->target == *target) {
        return;
    }
    Watched next;
    next.target = *target;
    next.window = target->window;
    next.owner = platform::window_owner(target->window);
    next.program = platform::ProcessHandle::open_to_wait(target->process_id);
    if (next.owner == 0 || (next.program && next.program->exit_code())) {
        throw core::EngineError{core::EngineErrc::unknown_window, "there is no such window to capture"};
    }
    // the same program's next window isn't a new start
    if (watched_ && watched_->target.process_id == target->process_id) {
        next.view = watched_->view;
    }
    if (!look(next)) {
        throw core::EngineError{core::EngineErrc::unknown_window, "there is no such window to capture"};
    }
    try {
        pipeline_->sources.set_sound(true);
    } catch (...) {
        // only standby turns it off, so this goes on
        enter_standby();
        throw;
    }
    standby_ = false;
    watched_ = std::move(next);
    pipeline_->sources.set_target_process(target->process_id);
    changed_.notify_all();
}

// what isn't shown or on a channel is let go by libobs
void TargetCapture::enter_standby()
{
    watched_.reset();
    standby_ = true;
    pipeline_->sources.set_sound(false);
    pipeline_->sources.set_target_process(0);
    pipeline_->sources.set_picture({.monitor = false});
}

// a copy, so the caller holds no lock
std::optional<core::CaptureTarget> TargetCapture::target() const
{
    const std::lock_guard lock{mutex_};
    if (standby_) {
        return core::CaptureTarget{.kind = core::CaptureTarget::Kind::standby};
    }
    return watched_ ? std::optional{watched_->target} : std::nullopt;
}

// a copy, so the caller holds no lock
std::string TargetCapture::name() const
{
    const std::lock_guard lock{mutex_};
    return watched_ ? watched_->target.name : std::string{};
}

// a look that fails is made again, as what is wrong may pass
void TargetCapture::run(std::stop_token stop)
{
    std::unique_lock lock{mutex_};
    while (!stop.stop_requested()) {
        if (!changed_.wait(lock, stop, [this] { return watched_.has_value(); })) {
            return;
        }
        // a new target was looked at already
        changed_.wait_for(lock, stop, kLookDelay, [] { return false; });
        if (stop.stop_requested() || !watched_) {
            continue;
        }
        Watched& watched = *watched_;
        try {
            if (!look(watched)) {
                blog(LOG_INFO, "%s has closed: capturing the monitor again", watched.target.name.c_str());
                watched_.reset();
                pipeline_->sources.set_target_process(0);
                pipeline_->sources.set_picture({});
            }
        } catch (const std::exception& error) {
            blog(LOG_WARNING, "can't follow the captured window: %s", error.what());
        }
    }
}

// a window that isn't a game's is over when it closes; a game goes on until its program ends, as games
// open a new window when they change the display mode
bool TargetCapture::look(Watched& watched)
{
    const bool game = watched.target.kind == core::CaptureTarget::Kind::game;
    if (watched.program && watched.program->exit_code()) {
        return false;
    }
    if (!is_open(watched)) {
        if (!game || !watched.program) {
            return false;
        }
        watched.window = platform::main_window_of(watched.target.process_id);
        watched.owner = platform::window_owner(watched.window);
    }
    const auto state = platform::window_state(watched.window);
    WindowSighting sighting;
    if (state) {
        sighting.open = true;
        sighting.minimized = state->minimized;
        sighting.takes_over_screen = state->in_use && platform::screen_is_taken_over();
        sighting.has_picture = pipeline_->sources.window_has_picture(watched.window);
    }
    const View view = watched.view.look(sighting, TargetView::Clock::now());

    CapturedPicture picture;
    picture.monitor = view != View::window;
    if (view == View::windows_monitor) {
        picture.monitor_id = platform::monitor_of_window(watched.window);
    } else if (state) {
        picture.window = watched.window;
    }
    pipeline_->sources.set_picture(picture);
    if (watched.shown != view) {
        watched.shown = view;
        blog(LOG_INFO, "capturing %s: %s", watched.target.name.c_str(), describe(view));
    }
    return true;
}

// a handle that Windows gave to another program's window has another owner. a hidden window of a
// game counts as closed, as some keep the old one when they open the next
bool TargetCapture::is_open(const Watched& watched)
{
    if (watched.window == 0 || platform::window_owner(watched.window) != watched.owner) {
        return false;
    }
    return watched.target.kind != core::CaptureTarget::Kind::game ||
           platform::window_state(watched.window).has_value();
}

} // namespace sentiment::obs

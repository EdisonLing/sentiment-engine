// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_controller.hpp"

#include <exception>
#include <utility>

namespace sentiment::launcher {

namespace {

// whether a program still has a process to wait for
bool alive(const ProgramSupervisor& program)
{
    return program.state() == ProgramState::running || program.state() == ProgramState::stopping;
}

} // namespace

// nothing is started until start()
LauncherController::LauncherController(Program& engine, Program& overlay, EngineActivity& activity,
                                       LauncherActions actions, std::function<void(const std::string&)> report)
    : activity_{activity}
    , actions_{std::move(actions)}
    , report_{std::move(report)}
    , engine_{"the engine", engine, kEngineStopTimeout, report_}
    , overlay_{"the overlay", overlay, kOverlayStopTimeout, report_}
{
}

// the engine first, so the overlay finds it sooner
void LauncherController::start(Clock::time_point now)
{
    engine_.start(now);
    overlay_.start(now);
}

// a restart waits here for the old engine to be gone
void LauncherController::update(Clock::time_point now)
{
    engine_.update(now);
    overlay_.update(now);
    if (restarting_engine_ && !quitting_ && engine_.state() == ProgramState::stopped) {
        restarting_engine_ = false;
        engine_.start(now);
    }
}

// quitting wins over a restart that is under way
void LauncherController::quit(Clock::time_point now)
{
    quitting_ = true;
    engine_.stop(now);
    overlay_.stop(now);
}

// an engine that isn't running just starts
void LauncherController::restart_engine(Clock::time_point now)
{
    if (quitting_) {
        return;
    }
    restarting_engine_ = true;
    // the old engine's state must not be shown for the new one
    activity_.on_disconnected();
    engine_.stop(now);
}

// the supervisor forces an engine that takes too long, so this ends
void LauncherController::end_session(const std::function<Clock::time_point()>& now,
                                     const std::function<void()>& pause)
{
    quit(now());
    while (alive(engine_)) {
        pause();
        engine_.update(now());
    }
}

// a program that already gave up or never ran counts as gone
bool LauncherController::finished() const
{
    return quitting_ && !alive(engine_) && !alive(overlay_);
}

// a process that is running may not be listening yet, and one that is stopping no longer counts
bool LauncherController::engine_reachable(const Activity& activity) const
{
    return activity.connected && engine_.state() == ProgramState::running;
}

// recording shows over clipping, as in the overlay
IconColour LauncherController::icon_colour(Clock::time_point now) const
{
    const Activity activity = activity_.current();
    if (!engine_reachable(activity)) {
        return IconColour::dark_grey;
    }
    if (activity.recording) {
        const bool lit = now.time_since_epoch() % kIconBlinkPeriod < kIconBlinkPeriod / 2;
        return lit ? IconColour::red : IconColour::dim_red;
    }
    return activity.clipping ? IconColour::red : IconColour::grey;
}

// built each time the menu opens, so the login mark is current
std::vector<MenuItem> LauncherController::menu(const std::function<Clock::time_point()>& now)
{
    const auto command = [this](const char* method) { return [this, method] { actions_.command(method); }; };
    const bool at_login = actions_.starts_at_login();
    std::vector<MenuItem> items{
        {L"Save clip", command("buffer.save")},
        {L"Start recording", command("recording.start")},
        {L"Stop recording", command("recording.stop")},
        {},
        {L"Open settings file", actions_.open_settings},
        {L"Open logs folder", actions_.open_logs},
        // the engine reads its settings only when it starts
        {L"Restart engine", [this, now] { restart_engine(now()); }},
        {L"Start at login",
         [this, at_login] {
             try {
                 actions_.set_start_at_login(!at_login);
             } catch (const std::exception& error) {
                 report_(std::string{"can't change start at login: "} + error.what());
             }
         },
         at_login},
        {},
        {L"Exit", [this, now] { quit(now()); }},
    };
    // pausing disarms the buffer; with no engine there is nothing to pause
    const Activity activity = activity_.current();
    if (engine_reachable(activity)) {
        items.insert(items.begin(), activity.clipping
                                        ? MenuItem{L"Pause clipping", command("buffer.disarm")}
                                        : MenuItem{L"Resume clipping", command("buffer.arm")});
    }
    return items;
}

} // namespace sentiment::launcher

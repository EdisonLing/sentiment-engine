// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "launcher/engine_activity.hpp"
#include "launcher/program_supervisor.hpp"
#include "launcher/tray_icon.hpp"
#include "platform/audio_devices.hpp"
#include "platform/monitors.hpp"

#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace sentiment::launcher {

// longer than the engine takes to finish its outputs (10 s each) and drop its clients (5 s)
inline constexpr std::chrono::seconds kEngineStopTimeout{30};
inline constexpr std::chrono::seconds kOverlayStopTimeout{5};

// the icon flashes while recording: red for the first half of each period, dim for the second
inline constexpr std::chrono::milliseconds kIconBlinkPeriod{1000};

// what the menu does outside the controller
struct LauncherActions {
    // sends a command to the engine
    std::function<void(const std::string& method)> command;
    std::function<void()> open_settings;
    std::function<void()> open_logs;
    // opens the folder clips are saved in; may throw
    std::function<void()> open_clips;
    std::function<bool()> starts_at_login;
    std::function<void(bool on)> set_start_at_login;
    // the monitors on the desktop
    std::function<std::vector<platform::MonitorInfo>()> monitors;
    // asks the engine to capture another one
    std::function<void(const std::string& id)> select_monitor;
    // the audio devices of one kind that are plugged in
    std::function<std::vector<platform::AudioDeviceInfo>(core::AudioKind kind)> audio_devices;
    // asks the engine to capture another one, the default or none
    std::function<void(core::AudioKind kind, const std::string& id)> select_audio_device;
    // whether the overlay's start animation is on
    std::function<bool()> border_animation;
    // remembers the choice and gives it to the next overlay start; may throw
    std::function<void(bool on)> set_border_animation;
    // whether the overlay shows in clips and recordings
    std::function<bool()> overlay_in_recordings;
    // like set_border_animation
    std::function<void(bool on)> set_overlay_in_recordings;
    // the name of the corner the overlay sits in, from kOverlayCorners
    std::function<std::string()> overlay_corner;
    // like set_border_animation
    std::function<void(const std::string& name)> set_overlay_corner;
    // whether the overlay shows its dot only while recording
    std::function<bool()> overlay_quiet;
    // like set_border_animation
    std::function<void(bool on)> set_overlay_quiet;
    // takes over overlay settings another program saved and gives them to the next overlay start;
    // true if any changed. called on every update
    std::function<bool()> refresh_overlay_settings;
};

// what the launcher does, without its window: supervises the engine and the overlay, builds the
// tray menu and carries out restarting and quitting. like the supervisors it is driven by the
// time its owner passes in
class LauncherController {
public:
    // activity is what the engine is doing, kept current by its owner. report receives the
    // problems worth telling the user
    LauncherController(Program& engine, Program& overlay, EngineActivity& activity, LauncherActions actions,
                       std::function<void(const std::string&)> report);

    // starts both programs
    void start(Clock::time_point now);

    // supervises both, finishes a restart and restarts the overlay for settings another program
    // changed; call often
    void update(Clock::time_point now);

    // stops both; they are not started again
    void quit(Clock::time_point now);

    // stops the engine and starts it again once it has gone
    void restart_engine(Clock::time_point now);

    // stops the overlay and starts it again once it has gone, as it reads its options only then
    void restart_overlay(Clock::time_point now);

    // quits and returns only when the engine has gone, since Windows ends the launcher as soon as
    // the end of a session has been handled. now reads the clock and pause waits a moment
    void end_session(const std::function<Clock::time_point()>& now, const std::function<void()>& pause);

    // true once quit() has been called and both programs have gone
    bool finished() const;

    ProgramState engine_state() const { return engine_.state(); }

    // what colour the tray icon is at this moment
    IconColour icon_colour(Clock::time_point now) const;

    // the lines of the tray menu; now gives the time when a line is chosen
    std::vector<MenuItem> menu(const std::function<Clock::time_point()>& now);

private:
    // the Display submenu: a line per monitor, the captured one marked
    MenuItem display_menu(const Activity& activity) const;

    // the submenu for one kind of audio: Windows's default, each device and Off, the chosen one
    // marked
    MenuItem audio_menu(core::AudioKind kind, const std::string& chosen) const;

    // what a line that changes an overlay setting does: stores it with save, then restarts the overlay
    std::function<void()> overlay_choice(const std::function<Clock::time_point()>& now, std::function<void()> save);

    // the Overlay corner submenu: a line per corner, the chosen one marked
    MenuItem corner_menu(const std::function<Clock::time_point()>& now);

    // the line that limits the overlay's dot to recordings, or shows it all the time again
    MenuItem quiet_item(const std::function<Clock::time_point()>& now);

    // the line that puts the overlay in clips and recordings or takes it out; the overlay restarts
    MenuItem recordings_item(const std::function<Clock::time_point()>& now);

    // the Start animation submenu; now gives the time when a line is chosen
    MenuItem animation_menu(const std::function<Clock::time_point()>& now);

    // whether there is an engine to pause or resume
    bool engine_reachable(const Activity& activity) const;

    EngineActivity& activity_;
    LauncherActions actions_;
    std::function<void(const std::string&)> report_;
    ProgramSupervisor engine_;
    ProgramSupervisor overlay_;
    Program& overlay_program_;
    bool restarting_engine_ = false;
    bool restarting_overlay_ = false;
    bool quitting_ = false;
};

} // namespace sentiment::launcher

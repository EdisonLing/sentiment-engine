// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_controller.hpp"

#include "launcher/launcher_settings.hpp"

#include <exception>
#include <filesystem>
#include <utility>

namespace sentiment::launcher {

namespace {

// whether a program still has a process to wait for
bool alive(const ProgramSupervisor& program)
{
    return program.state() == ProgramState::running || program.state() == ProgramState::stopping;
}

// text for Windows from UTF-8
std::wstring widen(const std::string& text)
{
    const std::u8string utf8{reinterpret_cast<const char8_t*>(text.data()), text.size()};
    return std::filesystem::path{utf8}.wstring();
}

// "2: DELL G2723H (1920x1080, primary)"; the number tells two of the same model apart
std::wstring monitor_label(std::size_t number, const platform::MonitorInfo& monitor)
{
    const std::wstring name = monitor.name.empty() ? L"Monitor" : widen(monitor.name);
    return std::to_wstring(number) + L": " + name + L" (" + std::to_wstring(monitor.bounds.width) + L"x" +
           std::to_wstring(monitor.bounds.height) + (monitor.primary ? L", primary)" : L")");
}

// the name Windows shows for the device
std::wstring audio_label(const platform::AudioDeviceInfo& device)
{
    return device.name.empty() ? L"Audio device" : widen(device.name);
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
    , overlay_program_{overlay}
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
    if (actions_.refresh_overlay_settings()) {
        restart_overlay(now);
    }
    if (restarting_engine_ && !quitting_ && engine_.state() == ProgramState::stopped) {
        restarting_engine_ = false;
        engine_.start(now);
    }
    if (restarting_overlay_ && !quitting_ && overlay_.state() == ProgramState::stopped) {
        restarting_overlay_ = false;
        overlay_.start(now);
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

// like the engine's restart
void LauncherController::restart_overlay(Clock::time_point now)
{
    if (quitting_) {
        return;
    }
    restarting_overlay_ = true;
    overlay_.stop(now);
}

// the supervisor forces an engine that takes too long, so this ends
void LauncherController::end_session(const std::function<Clock::time_point()>& now,
                                     const std::function<void()>& pause)
{
    quit(now());
    // Windows won't wait for decoration
    overlay_program_.terminate();
    while (alive(engine_) || alive(overlay_)) {
        pause();
        engine_.update(now());
        overlay_.update(now());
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

// listed when the menu opens, so monitors plugged in since are there
MenuItem LauncherController::display_menu(const Activity& activity) const
{
    MenuItem display{L"Display"};
    for (const platform::MonitorInfo& monitor : actions_.monitors()) {
        display.children.push_back({monitor_label(display.children.size() + 1, monitor),
                                    [this, id = monitor.id] { actions_.select_monitor(id); },
                                    monitor.id == activity.monitor});
    }
    return display;
}

// listed when the menu opens, like the monitors
MenuItem LauncherController::audio_menu(core::AudioKind kind, const std::string& chosen) const
{
    MenuItem menu{kind == core::AudioKind::desktop ? L"Desktop audio" : L"Microphone"};
    const auto line = [&](std::wstring label, std::string id) {
        const bool checked = id == chosen;
        menu.children.push_back(
            {std::move(label), [this, kind, id = std::move(id)] { actions_.select_audio_device(kind, id); }, checked});
    };
    line(L"Windows default", core::kDefaultAudioDevice);
    for (const platform::AudioDeviceInfo& device : actions_.audio_devices(kind)) {
        line(audio_label(device), device.id);
    }
    line(L"Off", core::kNoAudioDevice);
    return menu;
}

// the overlay is restarted to take the choice, which also plays the new animation once
MenuItem LauncherController::animation_menu(const std::function<Clock::time_point()>& now)
{
    const bool on = actions_.border_animation();
    const auto choose = [this, now](bool wanted) {
        return [this, now, wanted] {
            try {
                actions_.set_border_animation(wanted);
            } catch (const std::exception& error) {
                report_(std::string{"can't save the start animation: "} + error.what());
            }
            restart_overlay(now());
        };
    };
    return MenuItem{L"Start animation", {}, false,
                    {{L"Off", choose(false), !on}, {L"Border lines", choose(true), on}}};
}

// a choice that can't be saved still holds for this run, so the overlay restarts either way
std::function<void()> LauncherController::overlay_choice(const std::function<Clock::time_point()>& now,
                                                         std::function<void()> save)
{
    return [this, now, save = std::move(save)] {
        try {
            save();
        } catch (const std::exception& error) {
            report_(std::string{"can't save the overlay setting: "} + error.what());
        }
        restart_overlay(now());
    };
}

// the names are what the setting holds, the labels only for the menu
MenuItem LauncherController::corner_menu(const std::function<Clock::time_point()>& now)
{
    const std::string chosen = actions_.overlay_corner();
    MenuItem menu{L"Overlay corner"};
    for (const OverlayCorner& corner : kOverlayCorners) {
        menu.children.push_back({corner.label,
                                 overlay_choice(now, [this, name = corner.name] { actions_.set_overlay_corner(name); }),
                                 corner.name == chosen});
    }
    return menu;
}

// ticked means quiet
MenuItem LauncherController::quiet_item(const std::function<Clock::time_point()>& now)
{
    const bool on = actions_.overlay_quiet();
    return MenuItem{L"Show dot only while recording",
                    overlay_choice(now, [this, on] { actions_.set_overlay_quiet(!on); }), on};
}

// the overlay is restarted to take the choice
MenuItem LauncherController::recordings_item(const std::function<Clock::time_point()>& now)
{
    const bool on = actions_.overlay_in_recordings();
    return MenuItem{L"Show overlay in recordings",
                    overlay_choice(now, [this, on] { actions_.set_overlay_in_recordings(!on); }), on};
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
        corner_menu(now),
        quiet_item(now),
        animation_menu(now),
        recordings_item(now),
        {L"Open clips folder",
         [this] {
             try {
                 actions_.open_clips();
             } catch (const std::exception& error) {
                 report_(std::string{"can't open the clips folder: "} + error.what());
             }
         }},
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
        // the submenus go above the separator that follows the recording lines
        std::ptrdiff_t place = 3;
        // an engine that names no monitor has none it can switch
        if (!activity.monitor.empty()) {
            if (MenuItem display = display_menu(activity); !display.children.empty()) {
                items.insert(items.begin() + place++, std::move(display));
            }
        }
        // an engine that doesn't say what it captures can't be asked to change it
        if (activity.desktop_audio) {
            items.insert(items.begin() + place++, audio_menu(core::AudioKind::desktop, *activity.desktop_audio));
        }
        if (activity.microphone) {
            items.insert(items.begin() + place++, audio_menu(core::AudioKind::microphone, *activity.microphone));
        }
        items.insert(items.begin(), activity.clipping
                                        ? MenuItem{L"Pause clipping", command("buffer.disarm")}
                                        : MenuItem{L"Resume clipping", command("buffer.arm")});
    }
    return items;
}

} // namespace sentiment::launcher

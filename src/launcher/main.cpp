// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/discovery.hpp"
#include "ipc/engine_follower.hpp"
#include "launcher/command_line.hpp"
#include "launcher/engine_activity.hpp"
#include "launcher/engine_commands.hpp"
#include "launcher/launcher_controller.hpp"
#include "launcher/launcher_settings.hpp"
#include "launcher/tray_icon.hpp"
#include "launcher/windows_program.hpp"
#include "platform/filesystem.hpp"
#include "platform/instance_lock.hpp"
#include "platform/login_item.hpp"
#include "ipc/wire_format.hpp"
#include "platform/audio_devices.hpp"
#include "platform/monitors.hpp"
#include "platform/named_event.hpp"
#include "platform/process.hpp"
#include "platform/program_log.hpp"

#include <boost/json/value.hpp>

#include <windows.h>

#include <shellapi.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace {

namespace launcher = sentiment::launcher;
namespace platform = sentiment::platform;
using launcher::Clock;
using launcher::ProgramState;

// dev and release builds run side by side, each with its own names
#ifdef SENTIMENT_DEV_BUILD
constexpr const char* kInstanceLockName = "Sentiment.Launcher.Dev";
constexpr const wchar_t* kWindowName = L"Sentiment launcher (dev)";
constexpr const wchar_t* kLoginItemName = L"Sentiment.Dev";
constexpr const wchar_t* kConfigFileName = L"engine-config-dev.json";
constexpr const char* kSettingsFileName = "launcher-config-dev.json";
constexpr const char* kLogName = "launcher-dev";
#else
constexpr const char* kInstanceLockName = "Sentiment.Launcher";
constexpr const wchar_t* kWindowName = L"Sentiment launcher";
constexpr const wchar_t* kLoginItemName = L"Sentiment";
constexpr const wchar_t* kConfigFileName = L"engine-config.json";
constexpr const char* kSettingsFileName = "launcher-config.json";
constexpr const char* kLogName = "launcher";
#endif

// text for Windows from the narrow text of our messages
std::wstring widen(const std::string& text)
{
    const int length = ::MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    ::MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

// opens a file or folder with whatever the user opens it with
void open_in_windows(const std::filesystem::path& path)
{
    ::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// messages from any thread, shown as notifications by the window's thread
class Reports {
public:
    // logs the message and keeps it for the next tick
    void add(const std::string& message)
    {
        const std::lock_guard lock{mutex_};
        std::cerr << message << std::endl;
        waiting_ = message;
    }

    // the latest message not yet taken
    std::optional<std::string> take()
    {
        const std::lock_guard lock{mutex_};
        return std::exchange(waiting_, std::nullopt);
    }

private:
    std::mutex mutex_;
    std::optional<std::string> waiting_;
};

} // namespace

// starts the engine and the overlay from its own folder, keeps them running and shows the tray
// icon until Exit. "--quit" closes the running launcher
int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)
{
    if (launcher::is_quit_request(::GetCommandLineW())) {
        return launcher::quit_running_launcher(kWindowName) ? 0 : 1;
    }
    // outside the try, so the fatal message below reaches the file too
    std::optional<platform::ProgramLog> log;
    try {
        const platform::InstanceLock lock{kInstanceLockName};
        if (!lock.acquired()) {
            return platform::kAlreadyRunningExitCode;
        }
        // only the instance that runs makes a log file, so refused starts never push real ones out
        log.emplace(platform::default_log_directory(), kLogName, std::cout, std::cerr);
        const std::filesystem::path executable = platform::executable_path();
        const std::filesystem::path folder = executable.parent_path();
        const std::filesystem::path discovery = sentiment::ipc::default_discovery_path();

        Reports reports;
        const auto report = [&reports](const std::string& message) { reports.add(message); };

        launcher::WindowsProgramSettings engine_settings;
        engine_settings.executable = folder / "sentiment-engine.exe";
        // not tied to the launcher's life: ending it with us would cut off a recording
        engine_settings.ask_to_stop = [&discovery] { return launcher::request_engine_shutdown(discovery); };
        engine_settings.running_pid = [&discovery] { return launcher::discovered_engine_pid(discovery); };
        launcher::WindowsProgram engine_program{engine_settings};

        // the overlay has nothing to save, so it ends with the launcher and is stopped by ending it
        launcher::WindowsProgramSettings overlay_settings;
        overlay_settings.executable = folder / "sentiment-overlay.exe";
        overlay_settings.launch.end_with_parent = true;
        // it is asked to finish, so a start animation can end with the exit one; the supervisor ends
        // it if it doesn't
        overlay_settings.ask_to_stop = [] { return platform::raise_named_event(platform::kOverlayStopEventName); };
        launcher::WindowsProgram overlay_program{overlay_settings};

        const std::filesystem::path settings_file = platform::local_app_data_dir() / "Sentiment" / kSettingsFileName;
        launcher::LauncherSettings own = launcher::load_launcher_settings(settings_file);
        const auto apply_settings = [&overlay_program, &own] {
            overlay_program.set_arguments(launcher::overlay_arguments(own));
        };
        apply_settings();
        // other programs may change the settings in the file while we run
        std::filesystem::file_time_type settings_seen{};
        const auto refresh_settings = [&] {
            const bool changed = launcher::refresh_launcher_settings(settings_file, own, settings_seen);
            if (changed) {
                apply_settings();
            }
            return changed;
        };
        // makes one choice from the menu and saves it, keeping what another program saved before it
        const auto change_settings = [&](const auto& change) {
            refresh_settings();
            // applied first, so it holds for this run even if it can't be saved
            change(own);
            apply_settings();
            launcher::save_launcher_settings(settings_file, own);
        };

        launcher::CommandSender commands{discovery, report};
        platform::LoginItem login{kLoginItemName};
        launcher::EngineActivity activity;
        launcher::LauncherController controller{
            engine_program,
            overlay_program,
            activity,
            {.command = [&commands](const std::string& method) { commands.send(method); },
             .open_settings =
                 [] { open_in_windows(platform::local_app_data_dir() / "Sentiment" / kConfigFileName); },
             .open_logs = [] { open_in_windows(platform::default_log_directory()); },
             .open_clips =
                 [] {
                     // read each time, so an edited file counts at once
                     const std::filesystem::path clips = launcher::load_clip_directory(
                         platform::local_app_data_dir() / "Sentiment" / kConfigFileName, platform::videos_dir());
                     // the engine only creates it with the first clip
                     std::filesystem::create_directories(clips);
                     open_in_windows(clips);
                 },
             .starts_at_login = [&] { return login.starts(executable); },
             .set_start_at_login =
                 [&](bool on) {
                     if (on) {
                         login.enable(executable);
                     } else {
                         login.disable();
                     }
                 },
             .monitors = [] { return platform::list_monitors(); },
             .select_monitor =
                 [&commands](const std::string& id) { commands.send("monitor.select", {{"id", id}}); },
             .audio_devices =
                 [](sentiment::core::AudioKind kind) {
                     return platform::list_audio_devices(kind == sentiment::core::AudioKind::desktop
                                                             ? platform::AudioDirection::output
                                                             : platform::AudioDirection::input);
                 },
             .select_audio_device =
                 [&commands](sentiment::core::AudioKind kind, const std::string& id) {
                     commands.send("audio.select",
                                   {{"kind", sentiment::ipc::audio_kind_name(kind)}, {"id", id}});
                 },
             .border_animation = [&own] { return own.border_animation; },
             .set_border_animation =
                 [&](bool on) { change_settings([on](auto& settings) { settings.border_animation = on; }); },
             .overlay_in_recordings = [&own] { return own.overlay_in_recordings; },
             .set_overlay_in_recordings =
                 [&](bool on) { change_settings([on](auto& settings) { settings.overlay_in_recordings = on; }); },
             .overlay_corner = [&own] { return own.overlay_corner; },
             .set_overlay_corner =
                 [&](const std::string& name) {
                     change_settings([&name](auto& settings) { settings.overlay_corner = name; });
                 },
             .overlay_quiet = [&own] { return own.overlay_quiet; },
             .set_overlay_quiet =
                 [&](bool on) { change_settings([on](auto& settings) { settings.overlay_quiet = on; }); },
             .refresh_overlay_settings = refresh_settings},
            report};

        // keeps the icon and menu current; declared after what it writes to, so it stops first
        const sentiment::ipc::EngineFollower follower{
            discovery,
            {.connected =
                 [&activity, &report](boost::json::value status) {
                     activity.on_connected(status);
                     if (activity.current().monitor_stand_in) {
                         report("The chosen display isn't connected, so the primary one is being recorded. "
                                "Pick another under Display, or reconnect it and restart the engine.");
                     }
                     const launcher::Activity reached = activity.current();
                     if (reached.desktop_audio_stand_in || reached.microphone_stand_in) {
                         const std::string what = reached.desktop_audio_stand_in ? "desktop audio device" : "microphone";
                         report("The chosen " + what + " isn't connected, so the default one is being recorded. "
                                "Pick another from the menu, or reconnect it and restart the engine.");
                     }
                 },
             .event = [&activity](boost::json::value notification) { activity.on_event(notification); },
             .disconnected = [&activity] { activity.on_disconnected(); },
             .problem = report}};

        const auto now = [] { return Clock::now(); };
        launcher::TrayIcon* icon = nullptr;
        const auto tick = [&] {
            controller.update(now());
            if (const auto message = reports.take()) {
                icon->notify(widen(*message));
            }
            icon->set_tooltip(controller.engine_state() == ProgramState::running ? L"Sentiment"
                                                                                  : L"Sentiment (engine stopped)");
            icon->set_colour(controller.icon_colour(now()));
            if (controller.finished()) {
                ::PostQuitMessage(0);
            }
        };
        const auto close = [&](bool session_ending) {
            if (session_ending) {
                controller.end_session(now, [] { std::this_thread::sleep_for(std::chrono::milliseconds{100}); });
            } else {
                controller.quit(now());
            }
        };

        // asked to hear of a sign-out before the programs we look after (the default is 0x280), so
        // the engine can be asked to stop before Windows ends it
        ::SetProcessShutdownParameters(0x300, 0);

        launcher::TrayIcon tray{kWindowName,
                                {.menu = [&] { return controller.menu(now); },
                                 .tick = tick,
                                 .close = close,
                                 .failed = [&](const std::string& what) { report(what); }}};
        icon = &tray;
        controller.start(now());

        MSG message;
        while (::GetMessageW(&message, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    } catch (const std::exception& error) {
        std::cerr << "fatal: " << error.what() << "\n";
        ::MessageBoxW(nullptr, widen(error.what()).c_str(), L"Sentiment launcher", MB_ICONERROR);
        return 1;
    }
    return 0;
}

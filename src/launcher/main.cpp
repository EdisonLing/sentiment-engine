// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/discovery.hpp"
#include "launcher/engine_commands.hpp"
#include "launcher/program_supervisor.hpp"
#include "launcher/tray_icon.hpp"
#include "launcher/windows_program.hpp"
#include "platform/filesystem.hpp"
#include "platform/instance_lock.hpp"
#include "platform/login_item.hpp"
#include "platform/process.hpp"
#include "platform/program_log.hpp"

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
#include <vector>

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
constexpr const char* kLogName = "launcher-dev";
#else
constexpr const char* kInstanceLockName = "Sentiment.Launcher";
constexpr const wchar_t* kWindowName = L"Sentiment launcher";
constexpr const wchar_t* kLoginItemName = L"Sentiment";
constexpr const wchar_t* kConfigFileName = L"engine-config.json";
constexpr const char* kLogName = "launcher";
#endif

// longer than the engine takes to finish its outputs (10 s each) and drop its clients (5 s)
constexpr std::chrono::seconds kEngineStopTimeout{30};
constexpr std::chrono::seconds kOverlayStopTimeout{5};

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
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR command_line, int)
{
    if (std::wstring{command_line} == L"--quit") {
        return launcher::quit_running_launcher(kWindowName) ? 0 : 1;
    }
    const platform::ProgramLog log{platform::default_log_directory(), kLogName, std::cout, std::cerr};
    try {
        const platform::InstanceLock lock{kInstanceLockName};
        if (!lock.acquired()) {
            return platform::kAlreadyRunningExitCode;
        }
        const std::filesystem::path executable = platform::executable_path();
        const std::filesystem::path folder = executable.parent_path();
        const std::filesystem::path discovery = sentiment::ipc::default_discovery_path();

        Reports reports;
        const auto report = [&reports](const std::string& message) { reports.add(message); };

        launcher::WindowsProgramSettings engine_settings;
        engine_settings.executable = folder / "sentiment-engine.exe";
        // not tied to the launcher's life: ending it with us would cut off a recording
        engine_settings.ask_to_stop = [&discovery] {
            launcher::send_engine_command(discovery, "engine.shutdown");
        };
        engine_settings.running_pid = [&discovery] { return launcher::discovered_engine_pid(discovery); };
        launcher::WindowsProgram engine_program{engine_settings};

        // the overlay has nothing to save, so it ends with the launcher and is stopped by ending it
        launcher::WindowsProgramSettings overlay_settings;
        overlay_settings.executable = folder / "sentiment-overlay.exe";
        overlay_settings.launch.end_with_parent = true;
        launcher::WindowsProgram overlay_program{overlay_settings};

        launcher::ProgramSupervisor engine{"the engine", engine_program, kEngineStopTimeout, report};
        launcher::ProgramSupervisor overlay{"the overlay", overlay_program, kOverlayStopTimeout, report};
        launcher::CommandSender commands{discovery, report};
        platform::LoginItem login{kLoginItemName};

        bool quitting = false;
        bool restart_engine = false;
        const auto quit = [&] {
            quitting = true;
            engine.stop(Clock::now());
            overlay.stop(Clock::now());
        };
        const auto running = [](const launcher::ProgramSupervisor& program) {
            return program.state() == ProgramState::running || program.state() == ProgramState::stopping;
        };

        launcher::TrayIcon* icon = nullptr;
        const auto menu = [&] {
            const auto command = [&commands](const char* method) {
                return [&commands, method] { commands.send(method); };
            };
            const bool starts_at_login = login.starts(executable);
            return std::vector<launcher::MenuItem>{
                {L"Save clip", command("buffer.save")},
                {L"Start recording", command("recording.start")},
                {L"Stop recording", command("recording.stop")},
                {},
                {L"Open settings file",
                 [] { open_in_windows(platform::local_app_data_dir() / "Sentiment" / kConfigFileName); }},
                {L"Open logs folder", [] { open_in_windows(platform::default_log_directory()); }},
                // the engine reads its settings only when it starts
                {L"Restart engine",
                 [&] {
                     engine.stop(Clock::now());
                     restart_engine = true;
                 }},
                {L"Start at login",
                 [&, starts_at_login] {
                     try {
                         if (starts_at_login) {
                             login.disable();
                         } else {
                             login.enable(executable);
                         }
                     } catch (const std::exception& error) {
                         report(std::string{"can't change start at login: "} + error.what());
                     }
                 },
                 starts_at_login},
                {},
                {L"Exit", quit},
            };
        };

        const auto tick = [&] {
            const Clock::time_point now = Clock::now();
            engine.update(now);
            overlay.update(now);
            if (restart_engine && engine.state() == ProgramState::stopped && !quitting) {
                restart_engine = false;
                engine.start(now);
            }
            if (const auto message = reports.take()) {
                icon->notify(widen(*message));
            }
            icon->set_tooltip(engine.state() == ProgramState::running ? L"Sentiment" : L"Sentiment (engine stopped)");
            if (quitting && !running(engine) && !running(overlay)) {
                ::PostQuitMessage(0);
            }
        };

        const auto close = [&](bool session_ending) {
            quit();
            // Windows ends the process once this returns, so wait here for the engine to finish
            while (session_ending && running(engine)) {
                std::this_thread::sleep_for(std::chrono::milliseconds{100});
                engine.update(Clock::now());
            }
        };

        launcher::TrayIcon tray{kWindowName, {menu, tick, close}};
        icon = &tray;
        engine.start(Clock::now());
        overlay.start(Clock::now());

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

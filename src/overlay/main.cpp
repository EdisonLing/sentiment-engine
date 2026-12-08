// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/discovery.hpp"
#include "ipc/engine_follower.hpp"
#include "overlay/badge_image.hpp"
#include "overlay/border_window.hpp"
#include "overlay/overlay_options.hpp"
#include "overlay/overlay_state.hpp"
#include "overlay/overlay_window.hpp"
#include "platform/instance_lock.hpp"
#include "platform/named_event.hpp"
#include "platform/monitors.hpp"
#include "platform/process.hpp"
#include "platform/program_log.hpp"

#include <boost/json/value.hpp>

#include <windows.h>

#include <atomic>
#include <exception>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace overlay = sentiment::overlay;

// one overlay per user and build, like the engine
#ifdef SENTIMENT_DEV_BUILD
constexpr const char* kInstanceLockName = "Sentiment.Overlay.Dev";
constexpr const char* kLogName = "overlay-dev";
#else
constexpr const char* kInstanceLockName = "Sentiment.Overlay";
constexpr const char* kLogName = "overlay";
#endif

// how often the window catches up with what the follower learned, and notices run out
constexpr UINT kRefreshMilliseconds = 100;

// the thread running the message loop, so Ctrl+C can end it
std::atomic<DWORD> g_main_thread = 0;

// ends the message loop on Ctrl+C, closing the console and the like
BOOL WINAPI on_console_event(DWORD)
{
    ::PostThreadMessageW(g_main_thread, WM_QUIT, 0, 0);
    return TRUE;
}

} // namespace

// shows the engine's state in a corner of the screen until Ctrl+C
int main(int argc, char* argv[])
{
    const std::vector<std::string> arguments{argv + 1, argv + argc};
    for (const std::string& argument : arguments) {
        if (argument == "--help") {
            std::cout << overlay::overlay_usage();
            return 0;
        }
    }
    // outside the try, so the fatal message below reaches the file too
    std::optional<sentiment::platform::ProgramLog> log;
    try {
        const overlay::OverlayOptions options = overlay::parse_overlay_options(arguments);
        const sentiment::platform::InstanceLock lock{std::string{kInstanceLockName}};
        if (!lock.acquired()) {
            std::cerr << "sentiment-overlay is already running\n";
            return sentiment::platform::kAlreadyRunningExitCode;
        }
        // only the instance that runs makes a log file, so refused starts never push real ones out
        log.emplace(sentiment::platform::default_log_directory(), kLogName, std::cout, std::cerr);

        const overlay::GdiplusSession gdiplus;
        overlay::OverlayWindow window{options};
        // costs nothing until it plays, and every play is behind options.border_animation: with
        // animations off nothing of it ever runs
        overlay::BorderWindow border{options.capturable};
        // raised by the launcher to ask it to finish
        const sentiment::platform::NamedEvent stop_asked{sentiment::platform::kOverlayStopEventName};
        bool closing = false;
        // a start waiting for the exit before it to finish, so one leads into the other
        bool start_waiting = false;
        std::string last_captured;

        // the follower's thread writes the state and the window thread reads it
        std::mutex mutex;
        overlay::OverlayState state{options.show_idle_dot};
        const sentiment::ipc::EngineFollower follower{
            sentiment::ipc::default_discovery_path(),
            {
                .connected =
                    [&](boost::json::value status) {
                        const std::lock_guard guard{mutex};
                        state.on_connected(status);
                    },
                .event =
                    [&](boost::json::value notification) {
                        const std::lock_guard guard{mutex};
                        state.on_event(notification, overlay::Clock::now());
                    },
                .disconnected =
                    [&] {
                        const std::lock_guard guard{mutex};
                        state.on_disconnected();
                    },
                .problem = [](std::string message) { std::cerr << message << std::endl; },
            }};

        g_main_thread = ::GetCurrentThreadId();
        ::SetConsoleCtrlHandler(&on_console_event, TRUE);
        std::cout << "overlay running; Ctrl+C to stop" << std::endl;

        // the screen the engine was recording, also once it has gone
        const auto play = [&](const overlay::BorderPlan& plan) {
            try {
                const overlay::ScreenRect screen = overlay::overlay_monitor(sentiment::platform::list_monitors(),
                                                                            options, last_captured);
                border.play(screen, overlay::badge_scale(screen.height), plan);
            } catch (const std::runtime_error&) {
                // no monitor to play on just now
            }
        };
        // ends the loop once nothing is left to play; an exit that is playing is finished first
        const auto quit_when_done = [&] {
            if (closing && !border.playing()) {
                ::PostQuitMessage(0);
            }
        };
        // asked to finish: plays the exit if an engine is there to say goodbye to
        const auto begin_closing = [&] {
            closing = true;
            start_waiting = false;
            bool connected = false;
            {
                const std::lock_guard guard{mutex};
                connected = state.connected();
            }
            if (overlay::plays_exit_on_close(options.border_animation, connected)) {
                play(overlay::kExitBorder);
            }
            quit_when_done();
        };

        ::SetTimer(nullptr, 0, kRefreshMilliseconds, nullptr);
        bool running = true;
        while (running) {
            // wakes for the stop request itself; once seen, the event stays raised, so it isn't waited on
            const HANDLE stop_handle = stop_asked.native_handle();
            const DWORD woken = ::MsgWaitForMultipleObjects(closing ? 0 : 1, closing ? nullptr : &stop_handle, FALSE,
                                                            INFINITE, QS_ALLINPUT);
            if (woken == WAIT_OBJECT_0 && !closing) {
                begin_closing();
            }
            MSG message;
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) {
                    running = false;
                    break;
                }
                // the loop's own timer has no window; the border's frame timer does
                if (message.message == WM_TIMER && message.hwnd == nullptr) {
                    overlay::Badge badge;
                    std::string captured;
                    bool clipping_started = false;
                    bool engine_left = false;
                    {
                        const std::lock_guard guard{mutex};
                        badge = state.badge(overlay::Clock::now());
                        captured = state.captured_monitor();
                        clipping_started = state.take_clipping_started();
                        engine_left = state.take_engine_left();
                    }
                    // kept where it was while there is no engine, so a restart doesn't make it jump
                    if (!captured.empty()) {
                        window.follow(captured);
                        // the recorded display was switched: the border glides across to it
                        if (!closing && options.border_animation && !last_captured.empty() &&
                            captured != last_captured) {
                            try {
                                const auto monitors = sentiment::platform::list_monitors();
                                const overlay::ScreenRect from =
                                    overlay::overlay_monitor(monitors, options, last_captured);
                                const overlay::ScreenRect to = overlay::overlay_monitor(monitors, options, captured);
                                if (!(from == to)) {
                                    border.slide(from, to, overlay::badge_scale(to.height));
                                }
                            } catch (const std::runtime_error&) {
                                // a monitor that is gone has nothing to glide from
                            }
                        }
                        last_captured = captured;
                    }
                    window.show(badge);
                    if (!closing && options.border_animation) {
                        start_waiting = start_waiting || clipping_started;
                        if (engine_left) {
                            play(overlay::kExitBorder);
                        } else if (start_waiting && !border.playing()) {
                            start_waiting = false;
                            play(overlay::kStartBorder);
                        }
                    }
                    quit_when_done();
                }
                ::DispatchMessageW(&message);
            }
        }
        ::SetConsoleCtrlHandler(&on_console_event, FALSE);
    } catch (const overlay::OptionsError& error) {
        std::cerr << error.what() << "\n" << overlay::overlay_usage();
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "fatal: " << error.what() << "\n";
        return 1;
    }
}

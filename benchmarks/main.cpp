// SPDX-License-Identifier: GPL-2.0-or-later

// sentiment-capture-benchmark: measures what capturing at high sizes and rates costs, see
// docs/development/performance.md

#include "capture_measurement.hpp"
#include "measure_capture.hpp"
#include "moving_picture.hpp"

#include "platform/engine_locks.hpp"
#include "platform/monitors.hpp"
#include "platform/process.hpp"

#include <windows.h>

#include <powrprof.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::benchmark::Measurement;
using sentiment::benchmark::Options;
using sentiment::benchmark::Picture;
using sentiment::platform::MonitorInfo;

// how the command starts itself for one picture: this, the file for the result, the picture, the
// buffer's seconds, the monitor's id and the folder for clips
constexpr const char* kMeasureArgument = "--measure-one";

// set by Ctrl+C or closing the console, from a thread of Windows's
std::atomic<bool> g_stop = false;
// set once everything is cleaned up
std::atomic<bool> g_finished = false;

// Windows ends the process as soon as this returns for a console that is closed, so it waits then
BOOL WINAPI on_console_event(DWORD event)
{
    g_stop = true;
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) {
        g_finished.wait(false);
    }
    return TRUE;
}

// a folder for the clips and results that goes with everything in it. its name is always the same, so
// what a run that was killed left is deleted by the next one; the engine locks keep two runs apart
class WorkFolder {
public:
    WorkFolder()
        : path_{std::filesystem::temp_directory_path() / "sentiment-capture-benchmark"}
    {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }

    ~WorkFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// keeps the screen on, and Windows awake, while it exists
class KeepAwake {
public:
    KeepAwake() { ::SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED); }
    ~KeepAwake() { ::SetThreadExecutionState(ES_CONTINUOUS); }

    KeepAwake(const KeepAwake&) = delete;
    KeepAwake& operator=(const KeepAwake&) = delete;
};

// whether the user's desktop is on the screen; behind the lock screen a capture is black
bool desktop_is_unlocked()
{
    const HDESK desktop = ::OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    if (desktop == nullptr) {
        return false;
    }
    ::CloseDesktop(desktop);
    return true;
}

// keeps the state of the screens that Windows reports, as it was turned to last
ULONG CALLBACK on_display_state(void* context, ULONG event, void* setting)
{
    if (event == PBT_POWERSETTINGCHANGE) {
        const auto* change = static_cast<const POWERBROADCAST_SETTING*>(setting);
        auto& off = *static_cast<std::atomic<bool>*>(context);
        off = change->DataLength > 0 && change->Data[0] == PowerMonitorOff;
    }
    return ERROR_SUCCESS;
}

// notices when Windows turns the screens off to save power. a capture is black then, and the numbers
// look better than they are
class DisplayWatch {
public:
    // Windows reports the state of now right after this
    DisplayWatch()
    {
        DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS parameters{&on_display_state, &off_};
        ::PowerSettingRegisterNotification(&GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_CALLBACK, &parameters, &handle_);
        std::this_thread::sleep_for(200ms);
    }

    ~DisplayWatch() { ::PowerSettingUnregisterNotification(handle_); }

    DisplayWatch(const DisplayWatch&) = delete;
    DisplayWatch& operator=(const DisplayWatch&) = delete;

    bool off() const { return off_; }

private:
    std::atomic<bool> off_ = false;
    HPOWERNOTIFY handle_ = nullptr;
};

// the main monitor, if there is one
std::optional<MonitorInfo> primary_monitor()
{
    for (const MonitorInfo& monitor : sentiment::platform::list_monitors()) {
        if (monitor.primary) {
            return monitor;
        }
    }
    return std::nullopt;
}

// how many pictures a second the main monitor shows
unsigned long refresh_rate()
{
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    return ::EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? mode.dmDisplayFrequency : 0;
}

// the command line as text; the arguments are ids, numbers and paths this program made itself, or
// options in plain ASCII
std::vector<std::string> narrow_arguments(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) {
        const std::u8string text = std::filesystem::path{argv[i]}.u8string();
        arguments.emplace_back(text.begin(), text.end());
    }
    return arguments;
}

// text of this program as Windows takes it
std::wstring widen(const std::string& text)
{
    return std::filesystem::path{std::u8string{text.begin(), text.end()}}.wstring();
}

// measures one picture in this process, and writes the result for the one that started it
int measure_one(const std::vector<std::string>& arguments, const std::filesystem::path& result_file,
                const std::filesystem::path& clip_directory)
{
    const Options options =
        sentiment::benchmark::parse_options({"--pictures", arguments.at(2), "--buffer-seconds", arguments.at(3)});
    const Measurement measurement = sentiment::benchmark::measure_capture(
        options.pictures.at(0),
        {.monitor_id = arguments.at(4), .buffer = options.buffer, .clip_directory = clip_directory});
    std::ofstream{result_file, std::ios::binary} << sentiment::benchmark::to_json(measurement);
    return 0;
}

// measures one picture in a process of its own, as libobs can be started only once in each, and so its
// processor time and memory are all the capture's. empty if the user stopped it
std::optional<Measurement> measure_in_own_process(const Picture& picture, const Options& options,
                                                  const MonitorInfo& monitor, const WorkFolder& folder)
{
    const std::filesystem::path result_file = folder.path() / "result.json";
    std::error_code ignored;
    std::filesystem::remove(result_file, ignored);
    const auto process = sentiment::platform::ProcessHandle::start(
        sentiment::platform::executable_path(),
        {.arguments = {widen(kMeasureArgument), result_file.wstring(), widen(to_text(picture)),
                       std::to_wstring(options.buffer.count()), widen(monitor.id), (folder.path() / "clips").wstring()},
         .end_with_parent = true});
    const auto give_up = std::chrono::steady_clock::now() + sentiment::benchmark::longest_measurement(options.buffer);
    while (!process.wait_for_exit(100ms)) {
        if (::GetAsyncKeyState(VK_ESCAPE) < 0) {
            g_stop = true;
        }
        const bool too_long = std::chrono::steady_clock::now() >= give_up;
        if (g_stop || too_long) {
            process.terminate();
            process.wait_for_exit(10s);
            if (g_stop) {
                return std::nullopt;
            }
            return Measurement{.picture = picture, .failure = "it didn't end in time"};
        }
    }
    std::ifstream file{result_file, std::ios::binary};
    if (!file) {
        return Measurement{.picture = picture, .failure = "it ended without a result"};
    }
    return sentiment::benchmark::measurement_from_json(std::string{std::istreambuf_iterator<char>{file}, {}});
}

// measures every picture and prints the table
int run_benchmark(const Options& options)
{
    // held until the end, so no engine starts meanwhile either: two would share the encoder, and the
    // numbers would be wrong for this one and frames would be lost in the other
    const sentiment::platform::EngineLocks locks;
    if (!locks.acquired()) {
        std::cerr << "sentiment-engine is running: exit Sentiment first (nothing was measured)" << std::endl;
        return sentiment::platform::kAlreadyRunningExitCode;
    }
    if (!desktop_is_unlocked()) {
        std::cerr << "the PC is locked, so there is nothing to capture (nothing was measured)" << std::endl;
        return 1;
    }
    const DisplayWatch display;
    if (display.off()) {
        std::cerr << "the screen is off, so there is nothing to capture (nothing was measured)" << std::endl;
        return 1;
    }
    const std::optional<MonitorInfo> monitor = primary_monitor();
    if (!monitor) {
        std::cerr << "there is no monitor to capture (nothing was measured)" << std::endl;
        return 1;
    }

    ::SetConsoleCtrlHandler(&on_console_event, TRUE);
    const KeepAwake awake;
    const WorkFolder folder;
    std::cout << "measuring " << options.pictures.size() << " pictures, about "
              << (options.buffer.count() + 20) * static_cast<long long>(options.pictures.size()) / 60 + 1
              << " minutes. hold Esc or press Ctrl+C to stop" << std::endl;
    std::vector<Measurement> measurements;
    {
        std::unique_ptr<sentiment::benchmark::MovingPicture> stripes;
        if (options.moving_picture) {
            stripes = std::make_unique<sentiment::benchmark::MovingPicture>(monitor->bounds);
        }
        for (const Picture& picture : options.pictures) {
            std::cout << to_text(picture) << "..." << std::endl;
            const std::optional<Measurement> measured = measure_in_own_process(picture, options, *monitor, folder);
            if (!measured) {
                std::cout << "stopped" << std::endl;
                break;
            }
            if (display.off()) {
                std::cout << "stopped: the screen went off, so this one doesn't count" << std::endl;
                break;
            }
            measurements.push_back(*measured);
        }
    }
    if (measurements.empty()) {
        return 1;
    }
    std::cout << "\nmain monitor " << monitor->bounds.width << "x" << monitor->bounds.height << " at " << refresh_rate()
              << " Hz showing " << (options.moving_picture ? "moving stripes" : "what was on it")
              << ", a full buffer of " << options.buffer.count()
              << " s, no sound; a clip save is the median of three\n\n"
              << sentiment::benchmark::to_table(measurements);
#ifdef SENTIMENT_DEV_BUILD
    std::cout << "\nthis is a Debug build, whose numbers say little: use the Release one\n";
#endif
    std::cout << std::flush;
    return 0;
}

} // namespace

// runs the benchmark, or one part of it when it was started by itself
int wmain(int argc, wchar_t** argv)
{
    int exit_code = 1;
    try {
        const std::vector<std::string> arguments = narrow_arguments(argc, argv);
        if (arguments.size() == 6 && arguments[0] == kMeasureArgument) {
            return measure_one(arguments, argv[2], argv[6]);
        }
        const Options options = sentiment::benchmark::parse_options(arguments);
        if (options.help) {
            std::cout << sentiment::benchmark::usage();
            return 0;
        }
        exit_code = run_benchmark(options);
    } catch (const sentiment::benchmark::OptionsError& error) {
        std::cerr << error.what() << "\n\n" << sentiment::benchmark::usage();
        exit_code = 2;
    } catch (const std::exception& error) {
        std::cerr << "the benchmark failed: " << error.what() << std::endl;
    }
    g_finished = true;
    g_finished.notify_all();
    return exit_code;
}

// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/clip_sound_listener.hpp"
#include "app/console_listener.hpp"
#include "config/engine_config.hpp"
#include "core/engine_error.hpp"
#include "core/event_fan_out.hpp"
#include "core/save_sound.hpp"
#include "core/scoped_listener.hpp"
#include "ctl/control.hpp"
#include "ipc/discovery.hpp"
#include "ipc/event_publisher.hpp"
#include "ipc/server.hpp"
#include "ipc/translator.hpp"
#include "ipc/wire_format.hpp"
#include "obs/capture_sources.hpp"
#include "obs/desktop_sound_source.hpp"
#include "obs/libobs_output.hpp"
#include "obs/monitor_choice.hpp"
#include "obs/obs_context.hpp"
#include "obs/obs_engine.hpp"
#include "platform/filesystem.hpp"
#include "platform/hotkey.hpp"
#include "platform/instance_lock.hpp"
#include "platform/monitors.hpp"
#include "platform/process.hpp"
#include "platform/program_log.hpp"
#include "platform/secure_random.hpp"
#include "platform/sound_player.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/signal_set.hpp>

#include <chrono>
#include <csignal>
#include <cstddef>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <string_view>
#include <utility>

namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

// dev and release builds use separate names, so a dev engine never collides with an installed one
#ifdef SENTIMENT_DEV_BUILD
constexpr std::string_view kInstanceLockName = "Sentiment.Engine.Dev";
constexpr const char* kLogName = "engine-dev";
#else
constexpr std::string_view kInstanceLockName = "Sentiment.Engine";
constexpr const char* kLogName = "engine";
#endif

// 32 random bytes can't be guessed
constexpr std::size_t kTokenBytes = 32;

// how long clients get to close politely on shutdown before they are dropped
constexpr std::chrono::seconds kShutdownGrace{5};

} // namespace

// takes the single-instance lock (a dev build first stops a dev engine that holds it), reads the config, starts libobs and the engine (arming the replay
// buffer if the config says so), starts the IPC server on a free port, publishes how to reach it,
// and runs the event loop until a shutdown finishes
int main()
{
    // outside the try, so the fatal message below reaches the file too
    std::optional<sentiment::platform::ProgramLog> log;
    try {
        // declared first so it's released last, after the discovery file is removed
        std::optional<sentiment::platform::InstanceLock> lock{std::in_place, std::string{kInstanceLockName}};
#ifdef SENTIMENT_DEV_BUILD
        // a new development build takes the place of the one that is running, as a developer who
        // starts it wants. stopped the way a client would, so it finishes a clip first and refuses
        // while it records, and this one then gives up
        if (!lock->acquired()) {
            std::cout << "a development engine is already running; asking it to stop" << std::endl;
            if (sentiment::ctl::run_command("stop", sentiment::ipc::default_discovery_path(), std::cout,
                                            std::cerr) == 0) {
                lock.reset();
                lock.emplace(std::string{kInstanceLockName});
            }
        }
#endif
        if (!lock->acquired()) {
            std::cerr << "sentiment-engine is already running\n";
            return sentiment::platform::kAlreadyRunningExitCode;
        }
        // only the instance that runs makes a log file, so refused starts never push real ones out
        log.emplace(sentiment::platform::default_log_directory(), kLogName, std::cout, std::cerr);

        // read first, so a config the engine can't use is reported before anything starts
        const std::filesystem::path config_path = sentiment::config::default_config_path();
        std::cout << "sentiment-engine " << SENTIMENT_VERSION << "\n"
                  << "config: " << sentiment::ipc::path_text(config_path) << "\n"
                  << "log: " << sentiment::ipc::path_text(log->path()) << std::endl;
        sentiment::config::EngineConfig config = sentiment::config::load_or_create_config(
            config_path, sentiment::config::default_config(sentiment::platform::videos_dir()));

        // the sound is only played if it can be kept out of the clips
        if (config.save_sound != sentiment::core::SaveSound::off) {
            config.libobs.capture.exclude_own_sound = sentiment::obs::desktop_sound_source_available();
            if (!config.libobs.capture.exclude_own_sound) {
                std::cerr << "no save sound: this Windows can't keep it out of the clips" << std::endl;
                config.save_sound = sentiment::core::SaveSound::off;
            }
        }

        // declared in the order they are built, so they are destroyed in the reverse: the engine
        // finishes its outputs and reports to the console before libobs shuts down
        const sentiment::obs::ObsContext obs_context{config.video};
        std::cout << "video: " << config.video.width << "x" << config.video.height << " at " << config.video.fps
                  << " fps" << std::endl;
        const std::vector<std::string> monitors = sentiment::obs::monitor_names();
        const std::vector<std::string> monitor_ids = sentiment::obs::monitor_ids();
        std::string primary;
        for (const sentiment::platform::MonitorInfo& monitor : sentiment::platform::list_monitors()) {
            if (monitor.primary) {
                primary = monitor.id;
            }
        }
        const auto captured = sentiment::obs::choose_monitor(monitor_ids, config.libobs.capture.monitor_id,
                                                             config.libobs.capture.monitor_index, primary);
        for (std::size_t i = 0; i < monitors.size(); ++i) {
            std::cout << "monitor " << i << ": " << monitors[i]
                      << (captured && i == captured->index ? "  <- captured" : "") << std::endl;
        }
        sentiment::app::ConsoleEngineListener console{std::cout};
        sentiment::obs::ObsEngineSettings engine_settings;
        engine_settings.recordings_directory = config.recordings_directory;
        engine_settings.clip_directory = config.libobs.clip_directory;
        sentiment::obs::ObsEngine engine{sentiment::obs::make_libobs_output_factories(obs_context, config.libobs),
                                         engine_settings};
        engine.set_listener(&console);
        if (config.auto_arm) {
            try {
                engine.arm_buffer();
                std::cout << "replay buffer armed" << std::endl;
            } catch (const sentiment::core::EngineError& e) {
                // the engine stays up: the buffer can be armed later
                std::cerr << "can't arm the replay buffer: " << e.what() << std::endl;
            }
        }

        // declared after the engine, so it is destroyed first: its thread calls the engine
        std::optional<sentiment::platform::GlobalHotkey> save_clip_hotkey;
        try {
            save_clip_hotkey.emplace(sentiment::platform::parse_hotkey(config.save_clip_hotkey), [&engine] {
                try {
                    engine.save_clip();
                } catch (const sentiment::core::EngineError& e) {
                    // e.g. the replay buffer isn't armed
                    std::cerr << "can't save a clip: " << e.what() << std::endl;
                }
            });
            std::cout << "press " << config.save_clip_hotkey << " to save a clip" << std::endl;
        } catch (const std::exception& e) {
            // the engine stays up, and the socket still works
            std::cerr << "hotkey " << config.save_clip_hotkey << " isn't active: " << e.what() << std::endl;
        }

        net::io_context ioc;
        net::signal_set signals{ioc, SIGINT, SIGTERM};
        std::shared_ptr<sentiment::ipc::Listener> listener;

        // closes clients politely; the event loop ends once they are gone. reached from a
        // signal or the engine.shutdown command, whichever comes first
        bool shutting_down = false;
        const auto shut_down = [&] {
            if (shutting_down) {
                return;
            }
            shutting_down = true;
            std::cout << "shutting down" << std::endl;
            listener->stop(kShutdownGrace, [&signals] { signals.cancel(); });
        };

        // the first signal shuts down gracefully; one during shutdown stops at once
        std::function<void(const boost::system::error_code&, int)> on_signal =
            [&](const boost::system::error_code& ec, int) {
                if (ec) {
                    return;
                }
                if (shutting_down) {
                    ioc.stop();
                    return;
                }
                shut_down();
                signals.async_wait(on_signal);
            };
        signals.async_wait(on_signal);

        // sends each engine event to every client. the translator uses it to send the reply to a
        // start ahead of the start's events
        sentiment::ipc::EventPublisher publisher{[&listener](std::string message) {
            listener->broadcast(std::move(message));
        }};

        // the shutdown is posted, since the translator asks from its own thread. a monitor chosen
        // while running is also the one captured next time
        sentiment::ipc::Translator translator{engine, [&ioc, &shut_down] { net::post(ioc, shut_down); },
                                              [&config_path](const std::string& id) {
                                                  sentiment::config::save_monitor_id(config_path, id);
                                              },
                                              [&config_path](sentiment::core::AudioKind kind, const std::string& id) {
                                                  sentiment::config::save_audio_device_id(config_path, kind, id);
                                              },
                                              &publisher};
        const std::string token = sentiment::platform::secure_random_hex(kTokenBytes);

        listener = std::make_shared<sentiment::ipc::Listener>(
            ioc, tcp::endpoint{net::ip::make_address("127.0.0.1"), 0}, token,
            [&translator](std::string_view message, sentiment::ipc::ReplySender reply) {
                translator.handle(message, std::move(reply));
            });
        listener->run();

        std::optional<sentiment::platform::SoundPlayer> save_sound;
        std::optional<sentiment::app::ClipSoundListener> clip_sound;
        if (config.save_sound != sentiment::core::SaveSound::off) {
            save_sound.emplace(sentiment::app::make_save_sound(config.save_sound));
            clip_sound.emplace(engine, [&save_sound] { save_sound->play(); });
        }

        // the console, every client and the save sound get each engine event
        std::vector<sentiment::core::EngineListener*> listeners{&console, &publisher};
        if (clip_sound) {
            listeners.push_back(&*clip_sound);
        }
        sentiment::core::EventFanOut events{std::move(listeners)};
        // taken back before events and publisher go, also when something below throws
        const sentiment::core::ScopedListener events_scope{engine, events, &console};

        // written only once the server is listening, so clients never find a dead port
        const sentiment::ipc::DiscoveryFile discovery{
            sentiment::ipc::default_discovery_path(),
            {.port = listener->port(),
             .token = token,
             .pid = sentiment::platform::current_process_id(),
             .protocol = sentiment::ipc::kProtocolVersion}};

        // the token is never printed; clients read it from the discovery file. flushed so the
        // message shows up right away even when output is redirected to a file
        std::cout << "sentiment-engine listening on ws://127.0.0.1:" << listener->port() << "\n"
                  << "discovery file: %LOCALAPPDATA%\\Sentiment\\" << discovery.path().filename().string()
                  << std::endl;
        ioc.run();
    } catch (const sentiment::config::ConfigError& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return sentiment::platform::kUnusableSettingsExitCode;
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}

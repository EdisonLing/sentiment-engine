// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine.hpp"
#include "ipc/event_publisher.hpp"
#include "ipc/json_rpc.hpp"

#include <boost/json/value.hpp>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

namespace sentiment::ipc {

// version of the command protocol, published in the discovery file; bumped on any change that
// would break existing clients
inline constexpr int kProtocolVersion = 1;

// engine error codes start at 10000 (clear of JSON-RPC, HTTP and websocket close codes), one
// block of 1000 per method area; engine.* uses 10000-10999. see docs/protocol.md

// engine is doing work it won't drop (e.g. recording); reserved in the protocol now so clients
// handle it before any command returns it
inline constexpr int kEngineBusy = 10001;

// engine failures that clients see as errors, one code per cause (docs/protocol.md)
inline constexpr int kBufferAlreadyArmed = 11001;
inline constexpr int kBufferNotArmed = 11002;
inline constexpr int kBufferStartFailed = 11003;
inline constexpr int kClipSaveInProgress = 11004;
inline constexpr int kAlreadyRecording = 12001;
inline constexpr int kNotRecording = 12002;
inline constexpr int kRecordingStartFailed = 12003;
inline constexpr int kUnknownMonitor = 13001;
inline constexpr int kMonitorNotSwitchable = 13002;
inline constexpr int kUnknownAudioDevice = 14001;
inline constexpr int kAudioNotSwitchable = 14002;

// turns client messages into engine calls and replies. commands that can take long (starting an
// output) run one at a time on a thread of its own and reply when they are done, so handle()
// always returns quickly and other commands are answered meanwhile
class Translator {
public:
    // registers every engine command with the dispatcher; the engine must outlive the translator.
    // request_shutdown starts a graceful engine shutdown and must return without waiting for it.
    // remember_monitor keeps a chosen monitor for the next start and throws if it can't; may be
    // left empty, which keeps nothing; remember_audio does the same for a chosen audio device.
    // events, if given, is where the engine's events go out: the reply to a command that starts an
    // output is then sent ahead of the events the start causes. it must outlive the translator
    Translator(core::Engine& engine, std::function<void()> request_shutdown,
               std::function<void(const std::string&)> remember_monitor = {},
               std::function<void(core::AudioKind, const std::string&)> remember_audio = {},
               EventPublisher* events = nullptr);

    // waits for a command that is running on the thread; those still queued are dropped
    ~Translator() = default;

    // handlers capture this, so copying would leave them pointing at the original
    Translator(const Translator&) = delete;
    Translator& operator=(const Translator&) = delete;

    // handles one client message; reply gets its answer, now or later, at most once, and never
    // for a notification
    void handle(std::string_view message, std::function<void(std::string)> reply) const;

private:
    // registers a command that starts an output: it runs on the thread, and its reply goes out
    // ahead of the events it causes
    void add_start(std::string method, CommandHandler handler);

    // queues work for the thread
    void run_later(std::function<void()> work);

    // the thread's loop: runs queued work in order until asked to stop
    void run(std::stop_token stop);

    // engine.ping: health check, answers without touching the engine
    boost::json::value handle_ping(const boost::json::value& params);

    // engine.shutdown: starts a graceful shutdown; the reply goes out before clients are closed
    boost::json::value handle_shutdown(const boost::json::value& params);

    // engine.status: what the buffer and the recording are doing
    boost::json::value handle_status(const boost::json::value& params);

    // monitor.list: the monitors that can be captured
    boost::json::value handle_monitor_list(const boost::json::value& params);

    // monitor.select: captures another monitor and remembers it
    boost::json::value handle_monitor_select(const boost::json::value& params);

    // audio.list: the devices of one kind
    boost::json::value handle_audio_list(const boost::json::value& params);

    // audio.select: captures another device and remembers it
    boost::json::value handle_audio_select(const boost::json::value& params);

    // buffer.arm
    boost::json::value handle_buffer_arm(const boost::json::value& params);

    // buffer.disarm
    boost::json::value handle_buffer_disarm(const boost::json::value& params);

    // buffer.save
    boost::json::value handle_buffer_save(const boost::json::value& params);

    // recording.start
    boost::json::value handle_recording_start(const boost::json::value& params);

    // recording.stop
    boost::json::value handle_recording_stop(const boost::json::value& params);

    core::Engine& engine_;
    std::function<void()> request_shutdown_;
    std::function<void(const std::string&)> remember_monitor_;
    std::function<void(core::AudioKind, const std::string&)> remember_audio_;
    EventPublisher* events_;
    JsonRpcDispatcher dispatcher_;

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<std::function<void()>> queue_;
    // last member: it uses the others, so it starts last and is stopped and joined first
    std::jthread thread_;
};

} // namespace sentiment::ipc

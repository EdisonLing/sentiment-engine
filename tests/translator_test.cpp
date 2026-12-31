// SPDX-License-Identifier: GPL-2.0-or-later

#include "fake_engine.hpp"
#include "ipc/event_publisher.hpp"
#include "ipc/json_rpc.hpp"
#include "ipc/translator.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace json = boost::json;

namespace {

using sentiment::core::EngineErrc;
using sentiment::core::EngineError;
using sentiment::core::OutputState;

// translator over a fake engine, whose shutdown requests are counted instead of acted on
class TranslatorTest : public ::testing::Test {
protected:
    // hands message to the translator and returns where its reply will be
    std::future<std::string> send(std::string_view message) const
    {
        const auto reply = std::make_shared<std::promise<std::string>>();
        translator_.handle(message, [reply](std::string sent) { reply->set_value(std::move(sent)); });
        return reply->get_future();
    }

    // handles message and returns its reply, or nullopt if none comes: starts answer from the
    // translator's own thread
    std::optional<std::string> reply_to(std::string_view message) const
    {
        std::future<std::string> reply = send(message);
        if (reply.wait_for(std::chrono::seconds{5}) != std::future_status::ready) {
            return std::nullopt;
        }
        return reply.get();
    }

    // sends the command, with params if there are any, and returns the parsed reply
    json::value call(std::string_view method, const std::string& params = {}) const
    {
        const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": ")" + std::string{method} + R"(")" +
                                    (params.empty() ? "" : R"(, "params": )" + params) + "}");
        EXPECT_TRUE(reply);
        return reply ? json::parse(*reply) : json::value{};
    }

    // whether the shutdown was requested, waiting for the translator's thread if it wasn't yet
    bool shutdown_requested() const
    {
        for (int i = 0; i < 500 && shutdown_requests_ == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return shutdown_requests_ > 0;
    }

    std::atomic<int> shutdown_requests_ = 0;
    sentiment::test::FakeEngine engine_;
    const sentiment::ipc::Translator translator_{engine_, [this] { ++shutdown_requests_; }};
};

} // namespace

TEST_F(TranslatorTest, RepliesPongToPing)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.ping"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply), json::parse(R"({"jsonrpc": "2.0", "id": 1, "result": "pong"})"));
    EXPECT_EQ(shutdown_requests_, 0);
}

TEST_F(TranslatorTest, RejectsUnknownMethod)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.missing"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply).at("error").at("code"), sentiment::ipc::kMethodNotFound);
}

// guards against: shutdown being acknowledged without actually starting
// expected: engine.shutdown replies with a null result and requests the shutdown exactly once,
// however often it is sent
// how: send the command twice and count calls to the injected shutdown callback; a start refused
// afterwards has been through the translator's queue checks, so nothing more is on its way
TEST_F(TranslatorTest, ShutdownRepliesAndRequestsShutdown)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.shutdown"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply), json::parse(R"({"jsonrpc": "2.0", "id": 1, "result": null})"));
    EXPECT_TRUE(shutdown_requested());
    EXPECT_TRUE(call("engine.shutdown").at("result").is_null());
    std::this_thread::sleep_for(std::chrono::milliseconds{50});
    EXPECT_EQ(shutdown_requests_, 1);
}

// guards against: a recording cut off by a client that wants the engine gone, also in the moment
// between the start being accepted and the engine's status showing it
// expected: engine.shutdown is refused with 10001 while a recording runs or starts, and accepted
// once it is stopping (the engine closes the file before it exits) or its start has failed
// how: ask in each state; the starting one by holding the fake engine inside the start
TEST_F(TranslatorTest, RefusesToShutDownWhileRecording)
{
    engine_.engine_status.recording = OutputState::active;
    EXPECT_EQ(call("engine.shutdown").at("error").at("code"), sentiment::ipc::kEngineBusy);
    engine_.engine_status.recording = OutputState::stopped;

    std::promise<void> entered;
    std::promise<void> finish;
    engine_.during_call = [&entered, done = finish.get_future().share()] {
        entered.set_value();
        done.wait_for(std::chrono::seconds{5});
    };
    engine_.failure = EngineError{EngineErrc::start_failed, "no encoder"};
    std::future<std::string> started = send(R"({"jsonrpc": "2.0", "id": 7, "method": "recording.start"})");
    ASSERT_EQ(entered.get_future().wait_for(std::chrono::seconds{5}), std::future_status::ready);
    EXPECT_EQ(call("engine.shutdown").at("error").at("code"), sentiment::ipc::kEngineBusy);
    finish.set_value();
    ASSERT_EQ(started.wait_for(std::chrono::seconds{5}), std::future_status::ready);
    EXPECT_EQ(shutdown_requests_, 0);

    engine_.engine_status.recording = OutputState::stopping;
    EXPECT_TRUE(call("engine.shutdown").as_object().contains("result"));
    EXPECT_TRUE(shutdown_requested());
}

// guards against: an engine that exits, or closes its clients, while a clip is being written
// expected: the shutdown is accepted at once but requested only after the save has ended, and
// nothing new starts meanwhile
// how: ask while the fake engine is saving, look that nothing was requested, then end the save
TEST_F(TranslatorTest, ShutsDownOnlyOnceTheClipBeingSavedIsDone)
{
    engine_.saving_clip = true;
    EXPECT_TRUE(call("engine.shutdown").at("result").is_null());
    for (const char* method : {"buffer.save", "buffer.arm", "recording.start"}) {
        EXPECT_EQ(call(method).at("error").at("code"), sentiment::ipc::kEngineBusy) << method;
    }
    EXPECT_TRUE(engine_.calls.empty());
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    EXPECT_EQ(shutdown_requests_, 0);

    engine_.saving_clip = false;
    EXPECT_TRUE(shutdown_requested());
}

// guards against: a shutdown that hangs for as long as a clip is late
TEST(TranslatorShutdownTest, ShutsDownWithoutAClipThatTakesTooLong)
{
    sentiment::test::FakeEngine engine;
    engine.saving_clip = true;
    std::promise<void> requested;
    const sentiment::ipc::Translator translator{
        engine, [&requested] { requested.set_value(); }, {}, {}, nullptr, {}, std::chrono::milliseconds{50}};
    translator.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.shutdown"})", [](std::string) {});
    EXPECT_EQ(requested.get_future().wait_for(std::chrono::seconds{5}), std::future_status::ready);
}

// guards against: a translator that can't be destroyed because a save never ends
TEST(TranslatorShutdownTest, StopsWaitingForAClipWhenDestroyed)
{
    sentiment::test::FakeEngine engine;
    engine.saving_clip = true;
    std::atomic<int> requests = 0;
    {
        const sentiment::ipc::Translator translator{engine, [&requests] { ++requests; }};
        translator.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.shutdown"})", [](std::string) {});
    }
    EXPECT_EQ(requests, 0);
}

// guards against: a command reaching the wrong engine call, or answering before the call ran
// expected: each command makes its one engine call and replies with a null result
// how: send each command and compare the fake engine's calls
TEST_F(TranslatorTest, EachCommandMakesItsEngineCall)
{
    const struct {
        const char* method;
        const char* call;
    } commands[] = {
        {"buffer.arm", "arm_buffer"},
        {"buffer.disarm", "disarm_buffer"},
        {"buffer.save", "save_clip"},
        {"recording.stop", "stop_recording"},
    };
    for (const auto& [method, call] : commands) {
        engine_.calls.clear();
        const json::value reply = this->call(method);
        EXPECT_TRUE(reply.at("result").is_null()) << method;
        EXPECT_EQ(engine_.calls, std::vector<std::string>{call}) << method;
    }
}

// guards against: a start holding up everyone else's commands while the encoders start
// expected: while an output is starting, handle() returns, a status request is answered, and the
// start's own reply comes once it is done
// how: hold the fake engine inside each start, ask for the status, then let the start finish
TEST_F(TranslatorTest, AnswersOtherCommandsWhileAnOutputIsStarting)
{
    for (const char* method : {"recording.start", "buffer.arm"}) {
        std::promise<void> entered;
        std::promise<void> finish;
        engine_.during_call = [&entered, done = finish.get_future().share()] {
            entered.set_value();
            // bounded, so a start that runs on this thread fails the test instead of hanging it
            done.wait_for(std::chrono::seconds{2});
        };
        std::future<std::string> started =
            send(R"({"jsonrpc": "2.0", "id": 7, "method": ")" + std::string{method} + R"("})");
        ASSERT_EQ(entered.get_future().wait_for(std::chrono::seconds{5}), std::future_status::ready) << method;

        EXPECT_TRUE(call("engine.status").as_object().contains("result")) << method;
        EXPECT_EQ(started.wait_for(std::chrono::seconds{0}), std::future_status::timeout) << method;

        finish.set_value();
        ASSERT_EQ(started.wait_for(std::chrono::seconds{5}), std::future_status::ready) << method;
        EXPECT_TRUE(json::parse(started.get()).as_object().contains("result")) << method;
        engine_.during_call = nullptr;
    }
}

// guards against: a page of clips that an app can't use: a date it can't read, a path in another
// encoding, or a limit that is ignored
// expected: each clip's path, length and UTC date with the total; limit and offset reach the
// engine, 100 and 0 when left out, and values out of range are refused
// how: list a known clip, then ask with several params
TEST_F(TranslatorTest, ListsClipsWithTheirPathLengthAndDate)
{
    using namespace std::chrono;
    const auto saved_at = sys_days{2026y / December / 23} + 22h + 7min + 5s + 900ms;
    engine_.clip_page = {{{u8"C:\\Clips\\Pok\u00e9mon__2026-12-23__23-07-05.mp4", 30000ms, saved_at}}, 7};
    EXPECT_EQ(call("clip.list").at("result"),
              json::parse("{\"clips\": [{\"path\": \"C:\\\\Clips\\\\Pok\xC3\xA9mon__2026-12-23__23-07-05.mp4\", "
                          "\"duration_ms\": 30000, \"date\": \"2026-12-23T22:07:05Z\"}], \"total\": 7}"));
    EXPECT_EQ(engine_.asked_clips, (std::pair<std::size_t, std::size_t>{100, 0}));

    const auto list = [this](const std::string& params) {
        const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "clip.list", "params": )" + params + "}");
        return json::parse(reply.value_or("{}"));
    };
    EXPECT_TRUE(list(R"({"limit": 500, "offset": 20})").as_object().contains("result"));
    EXPECT_EQ(engine_.asked_clips, (std::pair<std::size_t, std::size_t>{500, 20}));
    for (const char* params : {R"({"limit": 0})", R"({"limit": 501})", R"({"offset": -1})", R"({"limit": "5"})",
                               R"({"limit": 1.5})", "[5]"}) {
        EXPECT_EQ(list(params).at("error").at("code"), sentiment::ipc::kInvalidParams) << params;
    }
}

TEST_F(TranslatorTest, RecordingStartRepliesWithTheFile)
{
    engine_.recording_path = u8"C:\\Videos\\r\u00e9cord.mp4";
    const json::value reply = call("recording.start");
    EXPECT_EQ(engine_.calls, std::vector<std::string>{"start_recording"});
    EXPECT_EQ(reply.at("result").at("path"), "C:\\Videos\\r\xC3\xA9"
                                             "cord.mp4");
}

TEST_F(TranslatorTest, StatusNamesEachState)
{
    engine_.engine_status = {OutputState::active, OutputState::stopping, true};
    engine_.engine_status.encoder_behind = sentiment::core::EncoderBehindCause::pc_busy;
    EXPECT_EQ(call("engine.status").at("result"),
              json::parse(R"({"buffer": "active", "recording": "stopping", "saving_clip": true, "monitor": null, "monitor_stand_in": false, "desktop_audio": "", "microphone": "", "desktop_audio_stand_in": false, "microphone_stand_in": false, "target": null, "buffer_waiting": false, "encoder_behind": true, "encoder_behind_cause": "pc_busy"})"));

    engine_.engine_status = {};
    EXPECT_EQ(call("engine.status").at("result"),
              json::parse(R"({"buffer": "stopped", "recording": "stopped", "saving_clip": false, "monitor": null, "monitor_stand_in": false, "desktop_audio": "", "microphone": "", "desktop_audio_stand_in": false, "microphone_stand_in": false, "target": null, "buffer_waiting": false, "encoder_behind": false, "encoder_behind_cause": null})"));
}

// guards against: a refusal reaching the client under the wrong code, so it can't tell "already
// armed" from "failed to start", or losing the message the user should see
// expected: every engine refusal becomes the error code docs/protocol.md lists for that command,
// with the engine's message
// how: make the fake engine throw each refusal from the commands that can raise it
TEST_F(TranslatorTest, MapsEveryEngineRefusalToItsCodeAndMessage)
{
    const struct {
        const char* method;
        EngineErrc failure;
        int code;
    } cases[] = {
        {"buffer.arm", EngineErrc::already_armed, 11001},
        {"buffer.arm", EngineErrc::start_failed, 11003},
        {"buffer.disarm", EngineErrc::not_armed, 11002},
        {"buffer.save", EngineErrc::not_armed, 11002},
        {"buffer.save", EngineErrc::save_in_progress, 11004},
        {"recording.start", EngineErrc::already_recording, 12001},
        {"recording.start", EngineErrc::start_failed, 12003},
        {"recording.stop", EngineErrc::not_recording, 12002},
    };
    for (const auto& [method, failure, code] : cases) {
        engine_.failure = EngineError{failure, "the message for the user"};
        const json::value error = call(method).at("error");
        EXPECT_EQ(error.at("code"), code) << method;
        EXPECT_EQ(error.at("message"), "the message for the user") << method;
    }
}

TEST_F(TranslatorTest, ListsTheMonitorsAndNamesTheCapturedOne)
{
    engine_.monitor_list = {{"a", "Left", 1920, 1080, false, true}, {"b", "", 3840, 2160, true, false}};
    engine_.engine_status.monitor = "a";
    EXPECT_EQ(call("monitor.list").at("result"), json::parse(R"([
        {"id": "a", "name": "Left", "width": 1920, "height": 1080, "primary": false, "captured": true},
        {"id": "b", "name": "", "width": 3840, "height": 2160, "primary": true, "captured": false}])"));
    EXPECT_EQ(call("engine.status").at("result").at("monitor"), "a");
}

// guards against: a target read wrongly, which would record something other than was asked for, or
// one that is half understood
// expected: a game and a window reach the engine with every field, null and a screen end the window,
// a refused screen leaves the window alone, and anything incomplete is refused before the engine
// hears of it
// how: send each and look at what the fake engine was told
TEST_F(TranslatorTest, SetsWhatIsCaptured)
{
    using sentiment::core::CaptureTarget;
    const auto set = [this](const std::string& target) {
        return call("capture.set_target", R"({"target": )" + target + "}");
    };
    EXPECT_TRUE(set(R"({"kind": "game", "name": "Elden Ring", "pid": 4294967295, "window": "18446744073709551615", "more": "ignored"})")
                    .at("result").is_null());
    EXPECT_EQ(engine_.capture_target,
              (CaptureTarget{CaptureTarget::Kind::game, "Elden Ring", 4294967295u, 18446744073709551615ull}));
    set(R"({"kind": "window", "pid": 7, "window": "42"})");
    EXPECT_EQ(engine_.capture_target, (CaptureTarget{CaptureTarget::Kind::window, "", 7, 42}));

    engine_.failure = EngineError{EngineErrc::unknown_monitor, "no"};
    EXPECT_EQ(set(R"({"kind": "screen", "monitor": "z"})").at("error").at("code"), sentiment::ipc::kUnknownMonitor);
    EXPECT_TRUE(engine_.capture_target);
    engine_.failure = EngineError{EngineErrc::unknown_window, "no"};
    EXPECT_EQ(set(R"({"kind": "window", "pid": 7, "window": "43"})").at("error").at("code"),
              sentiment::ipc::kUnknownWindow);
    engine_.failure.reset();

    set(R"({"kind": "screen", "monitor": "b"})");
    EXPECT_EQ(engine_.selected_monitor, "b");
    EXPECT_FALSE(engine_.capture_target);
    set(R"({"kind": "game", "pid": 7, "window": "42"})");
    EXPECT_TRUE(set("null").at("result").is_null());
    EXPECT_FALSE(engine_.capture_target);

    engine_.calls.clear();
    for (const char* bad : {"3", "{}", R"({"kind": "tab"})", R"({"kind": "screen"})", R"({"kind": "game", "pid": 7})",
                            R"({"kind": "game", "window": "42"})", R"({"kind": "game", "pid": 0, "window": "42"})",
                            R"({"kind": "game", "pid": 4294967296, "window": "42"})",
                            R"({"kind": "game", "pid": 7, "window": 42})", R"({"kind": "game", "pid": 7, "window": "0"})",
                            R"({"kind": "game", "pid": 7, "window": "42x"})", R"({"kind": "game", "pid": 7, "window": "-1"})",
                            R"({"kind": "game", "pid": 7, "window": "18446744073709551616"})"}) {
        EXPECT_EQ(set(bad).at("error").at("code"), sentiment::ipc::kInvalidParams) << bad;
    }
    EXPECT_EQ(call("capture.set_target").at("error").at("code"), sentiment::ipc::kInvalidParams);
    EXPECT_TRUE(engine_.calls.empty());
}

// guards against: standby that a client can't ask for or see, and a save or recording in it that looks
// like a fault of the buffer
// expected: it reaches the engine, the status shows it, what it refuses has its own code, and a buffer
// that can't start again after it has the buffer's
TEST_F(TranslatorTest, TellsThatTheEngineIsInStandby)
{
    using sentiment::core::CaptureTarget;
    const CaptureTarget standby{.kind = CaptureTarget::Kind::standby};
    EXPECT_TRUE(call("capture.set_target", R"({"target": {"kind": "standby"}})").at("result").is_null());
    EXPECT_EQ(engine_.capture_target, standby);
    engine_.engine_status.target = standby;
    engine_.engine_status.buffer_waiting = true;
    const json::value status = call("engine.status").at("result");
    EXPECT_EQ(status.at("target"), json::parse(R"({"kind": "standby"})"));
    EXPECT_TRUE(status.at("buffer_waiting").as_bool());
    engine_.failure = EngineError{EngineErrc::in_standby, "waiting"};
    EXPECT_EQ(call("buffer.save").at("error").at("code"), 16003);
    EXPECT_EQ(call("recording.start").at("error").at("code"), 16003);
    engine_.failure = EngineError{EngineErrc::start_failed, "no encoder"};
    EXPECT_EQ(call("capture.set_target", R"({"target": null})").at("error").at("code"), 11003);
    EXPECT_EQ(call("monitor.select", R"({"id": "a"})").at("error").at("code"), 11003);
}

// guards against: a choice that is lost at the next start, or one that was refused being saved and
// stopping the engine from starting
// expected: a switch is remembered; a failure to remember is reported while the switch stands; a
// refused switch and bad params remember nothing
// how: select through a translator whose memory can be made to fail
TEST(TranslatorMonitorTest, RemembersOnlyASwitchThatHappened)
{
    sentiment::test::FakeEngine engine;
    std::vector<std::string> remembered;
    bool refuse = false;
    const sentiment::ipc::Translator translator{engine, [] {}, [&](const std::string& id) {
                                                    if (refuse) {
                                                        throw std::runtime_error{"read only"};
                                                    }
                                                    remembered.push_back(id);
                                                }};
    const auto select = [&translator](const std::string& params) {
        // answered from the translator's own thread
        const auto reply = std::make_shared<std::promise<std::string>>();
        std::future<std::string> sent = reply->get_future();
        translator.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "monitor.select", "params": )" + params + "}",
                          [reply](std::string text) { reply->set_value(std::move(text)); });
        const bool answered = sent.wait_for(std::chrono::seconds{5}) == std::future_status::ready;
        EXPECT_TRUE(answered) << params;
        return answered ? json::parse(sent.get()) : json::value{};
    };

    EXPECT_EQ(select(R"({"id": "b"})").at("result"), json::parse(R"({"saved": true})"));
    EXPECT_EQ(engine.selected_monitor, "b");
    EXPECT_EQ(remembered, std::vector<std::string>{"b"});

    refuse = true;
    EXPECT_EQ(select(R"({"id": "c"})").at("result"), json::parse(R"({"saved": false, "problem": "read only"})"));
    EXPECT_EQ(engine.selected_monitor, "c");

    refuse = false;
    engine.failure = EngineError{EngineErrc::unknown_monitor, "no"};
    EXPECT_EQ(select(R"({"id": "d"})").at("error").at("code"), sentiment::ipc::kUnknownMonitor);
    engine.failure = EngineError{EngineErrc::monitor_not_switchable, "no"};
    EXPECT_EQ(select(R"({"id": "d"})").at("error").at("code"), sentiment::ipc::kMonitorNotSwitchable);
    engine.failure.reset();
    for (const char* params : {"{}", R"({"id": 3})", R"({"id": ""})", "[]"}) {
        EXPECT_EQ(select(params).at("error").at("code"), sentiment::ipc::kInvalidParams) << params;
    }
    EXPECT_EQ(remembered, std::vector<std::string>{"b"});
}

TEST_F(TranslatorTest, ListsTheAudioDevicesOfAKind)
{
    engine_.audio_list = {{"a", "Speakers", true, false}, {"b", "Headset", false, true}};
    const json::value reply = json::parse(R"([
        {"id": "a", "name": "Speakers", "default": true, "captured": false},
        {"id": "b", "name": "Headset", "default": false, "captured": true}])");
    std::string sent;
    translator_.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "audio.list", "params": {"kind": "desktop"}})",
                       [&sent](std::string message) { sent = std::move(message); });
    EXPECT_EQ(json::parse(sent).at("result"), reply);
}

// guards against: a device chosen for the wrong kind, a choice lost at the next start, or a
// refused one being saved
// expected: only a switch that happened is remembered, with its kind; "" (off) is a valid id
// how: select through a translator with a recording remember function, then break each part
TEST(TranslatorAudioTest, SelectsAndRemembersTheDeviceOfAKind)
{
    sentiment::test::FakeEngine engine;
    std::vector<std::pair<sentiment::core::AudioKind, std::string>> remembered;
    sentiment::ipc::Translator translator{
        engine, [] {}, {},
        [&](sentiment::core::AudioKind kind, const std::string& id) { remembered.emplace_back(kind, id); }};
    const auto select = [&translator](const std::string& params) {
        std::string reply;
        translator.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "audio.select", "params": )" + params + "}",
                          [&reply](std::string sent) { reply = std::move(sent); });
        return json::parse(reply);
    };

    EXPECT_EQ(select(R"({"kind": "microphone", "id": ""})").at("result"), json::parse(R"({"saved": true})"));
    ASSERT_TRUE(engine.selected_audio);
    EXPECT_EQ(engine.selected_audio->first, sentiment::core::AudioKind::microphone);
    ASSERT_EQ(remembered.size(), 1u);
    EXPECT_EQ(remembered[0].first, sentiment::core::AudioKind::microphone);

    engine.failure = EngineError{EngineErrc::unknown_audio_device, "no"};
    EXPECT_EQ(select(R"({"kind": "desktop", "id": "x"})").at("error").at("code"), sentiment::ipc::kUnknownAudioDevice);
    engine.failure = EngineError{EngineErrc::audio_not_switchable, "no"};
    EXPECT_EQ(select(R"({"kind": "desktop", "id": "x"})").at("error").at("code"), sentiment::ipc::kAudioNotSwitchable);
    engine.failure.reset();
    for (const char* params : {"{}", R"({"kind": "other", "id": "a"})", R"({"kind": "desktop"})",
                               R"({"kind": "desktop", "id": 3})", "[]"}) {
        EXPECT_EQ(select(params).at("error").at("code"), sentiment::ipc::kInvalidParams) << params;
    }
    EXPECT_EQ(remembered.size(), 1u);
}

// guards against: events of a restarted buffer overtaking the reply, so a client thinks clipping
// stopped by itself; other clients not hearing of the change; an unusable file changing anything
// or losing its message
// expected: the reply, then what the change caused, then settings.applied with the reply's fields; no
// event when nothing changed; 15001 with the message for a file that can't be used
// how: apply through a translator whose function reports a buffer restart, nothing, then a failure
TEST(TranslatorSettingsTest, AppliesTheSettingsAndTellsEveryClient)
{
    std::mutex mutex;
    std::vector<json::value> sent;
    const auto note = [&](const std::string& message) {
        const std::lock_guard lock{mutex};
        sent.push_back(json::parse(message));
    };
    const auto wait_for_messages = [&](std::size_t count) {
        for (int i = 0; i < 500; ++i) {
            {
                const std::lock_guard lock{mutex};
                if (sent.size() >= count) {
                    return true;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return false;
    };
    sentiment::test::FakeEngine engine;
    sentiment::ipc::EventPublisher publisher{note};
    std::function<sentiment::core::AppliedSettings()> apply = [&publisher] {
        publisher.on_buffer_stopped(sentiment::core::StopReason::requested);
        publisher.on_buffer_armed();
        return sentiment::core::AppliedSettings{.applied = {"fps"}, .buffer_restarted = true};
    };
    const sentiment::ipc::Translator translator{engine, [] {}, {}, {}, &publisher, [&apply] { return apply(); }};
    constexpr std::string_view kApply = R"({"jsonrpc": "2.0", "id": 1, "method": "settings.apply"})";

    translator.handle(kApply, note);
    ASSERT_TRUE(wait_for_messages(4));
    EXPECT_EQ(sent[0].at("result"), json::parse(R"({"applied": ["fps"], "waiting": [], "needs_restart": [],
                                                    "problems": [], "buffer_restarted": true})"));
    EXPECT_EQ(sent[1].at("method"), "buffer.stopped");
    EXPECT_EQ(sent[2].at("method"), "buffer.armed");
    EXPECT_EQ(sent[3].at("method"), "settings.applied");
    EXPECT_EQ(sent[3].at("params"), sent[0].at("result"));

    apply = [] { return sentiment::core::AppliedSettings{}; };
    translator.handle(kApply, note);
    ASSERT_TRUE(wait_for_messages(5));
    apply = []() -> sentiment::core::AppliedSettings { throw std::runtime_error{"\"fps\": must be a whole number"}; };
    translator.handle(kApply, note);
    ASSERT_TRUE(wait_for_messages(6));
    EXPECT_TRUE(sent[4].as_object().contains("result"));
    EXPECT_EQ(sent[5].at("error").at("code"), sentiment::ipc::kSettingsUnusable);
    EXPECT_EQ(sent[5].at("error").at("message"), "\"fps\": must be a whole number");
}

// a translator without settings to apply says so, rather than reporting that nothing changed
TEST_F(TranslatorTest, OffersNoSettingsToApplyWithoutAFunctionForIt)
{
    EXPECT_EQ(call("settings.apply").at("error").at("code"), sentiment::ipc::kMethodNotFound);
}

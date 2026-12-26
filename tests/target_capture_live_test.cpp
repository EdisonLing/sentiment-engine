// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/engine_error.hpp"
#include "interactive_desktop.hpp"
#include "log_capture.hpp"
#include "obs/libobs_output.hpp"
#include "obs/obs_context.hpp"
#include "obs/output.hpp"
#include "platform/process.hpp"
#include "platform/program_window.hpp"
#include "test_window.hpp"

#include <gtest/gtest.h>
#include <obs.h>

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using sentiment::core::CaptureTarget;
using sentiment::core::EngineErrc;
using sentiment::core::EngineError;
using sentiment::obs::CapturePipeline;
using sentiment::obs::LibobsSettings;
using sentiment::obs::ObsContext;
using sentiment::obs::VideoSettings;
using sentiment::platform::ProcessHandle;
using sentiment::platform::WindowHandle;
using sentiment::test::LogCapture;

namespace {

// brightness in the video, where black is 16 and white 235
constexpr int kBlack = 16;
constexpr int kTolerance = 6;

// the brightness of the newest frame libobs drew, in its middle and near its left edge. a window
// that is 4:3 leaves the edge of a 16:9 picture free: it is black, or whatever shows behind it
class Picture {
public:
    Picture() { obs_add_raw_video_callback(nullptr, &Picture::on_frame, this); }
    ~Picture() { obs_remove_raw_video_callback(&Picture::on_frame, this); }

    Picture(const Picture&) = delete;
    Picture& operator=(const Picture&) = delete;

    // waits until a frame has the brightness in its middle and a black edge
    bool shows_only(int luma) const
    {
        return wait_for([&] { return is_only(luma); });
    }

    // whether the newest frame looks like that
    bool is_only(int luma) const { return is(middle(), luma) && is(edge(), kBlack); }

    // whether the edge stays black for the time
    bool stays_black_at_the_edge(std::chrono::milliseconds time) const
    {
        const auto until = std::chrono::steady_clock::now() + time;
        while (std::chrono::steady_clock::now() < until) {
            if (!is(edge(), kBlack)) {
                return false;
            }
            std::this_thread::sleep_for(10ms);
        }
        return true;
    }

    // waits for the condition, giving up after 10 s
    template <typename Condition>
    static bool wait_for(Condition condition)
    {
        const auto give_up = std::chrono::steady_clock::now() + 10s;
        while (!condition()) {
            if (std::chrono::steady_clock::now() >= give_up) {
                return false;
            }
            std::this_thread::sleep_for(10ms);
        }
        return true;
    }

    int middle() const
    {
        const std::lock_guard lock{mutex_};
        return middle_;
    }

    int edge() const
    {
        const std::lock_guard lock{mutex_};
        return edge_;
    }

private:
    static bool is(int luma, int expected) { return luma >= expected - kTolerance && luma <= expected + kTolerance; }

    // the first plane is the brightness, one byte for each pixel
    static void on_frame(void* data, video_data* frame)
    {
        auto* self = static_cast<Picture*>(data);
        obs_video_info video{};
        obs_get_video_info(&video);
        const std::uint8_t* row = frame->data[0] + static_cast<std::size_t>(video.output_height / 2) * frame->linesize[0];
        const std::lock_guard lock{self->mutex_};
        self->middle_ = row[video.output_width / 2];
        self->edge_ = row[video.output_width / 50];
    }

    mutable std::mutex mutex_;
    int middle_ = 0;
    int edge_ = 0;
};

// a program with a window, which ends with the test
class WindowProgram {
public:
    WindowProgram()
        : process_{ProcessHandle::start(SENTIMENT_TEST_PROGRAM, {.arguments = {L"window"}, .end_with_parent = true})}
    {
        Picture::wait_for([this] { return window() != 0; });
    }
    ~WindowProgram() { end(); }

    WindowProgram(const WindowProgram&) = delete;
    WindowProgram& operator=(const WindowProgram&) = delete;

    WindowHandle window() const { return sentiment::platform::main_window_of(process_.id()); }
    HWND hwnd() const { return reinterpret_cast<HWND>(static_cast<std::uintptr_t>(window())); }

    // the target a client would send for it
    CaptureTarget target(CaptureTarget::Kind kind) const { return {kind, "Test Game", process_.id(), window()}; }

    void end()
    {
        process_.terminate();
        process_.wait_for_exit(5s);
    }

private:
    ProcessHandle process_;
};

// the engine's capture on real libobs, with a picture that is wider than the window
struct Capture {
    LogCapture log;
    ObsContext context{VideoSettings{1280, 720, 60}, log.handler()};
    sentiment::obs::OutputFactories factories = sentiment::obs::make_libobs_output_factories(context, LibobsSettings{});
    Picture picture;
};

} // namespace

// guards against: the desktop in clips of a game, a game that is lost when it opens another window
// or is minimized, and a capture that never comes back to the monitor
// expected: the window alone, fitted to the picture with black around it, although it is behind
// every other window; black while it is minimized; the program's next window by itself; and the
// monitor once the program has ended
// how: capture a program with a window of one color, whose place and shape tell it from the desktop,
// and measure the frames libobs draws. the window opens behind the others and never takes the focus
TEST(TargetCaptureLiveTest, FollowsAGameFromItsFirstWindowToItsEnd)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    Capture capture;
    WindowProgram program;
    ASSERT_NE(program.window(), 0u);
    std::this_thread::sleep_for(500ms);

    const auto asked = std::chrono::steady_clock::now();
    capture.factories.windows->capture(program.target(CaptureTarget::Kind::game));
    EXPECT_TRUE(capture.picture.shows_only(sentiment::test::kFirstWindowLuma))
        << capture.picture.middle() << " " << capture.picture.edge();
    RecordProperty("switch_ms", static_cast<int>((std::chrono::steady_clock::now() - asked) / 1ms));
    EXPECT_EQ(capture.factories.visible_app(), "Test Game");
    EXPECT_TRUE(capture.picture.stays_black_at_the_edge(1s));

    const HWND first = program.hwnd();
    ::ShowWindowAsync(first, SW_SHOWMINNOACTIVE);
    EXPECT_TRUE(capture.picture.shows_only(kBlack));
    EXPECT_TRUE(capture.picture.stays_black_at_the_edge(3s));
    ::ShowWindowAsync(first, SW_SHOWNOACTIVATE);
    EXPECT_TRUE(capture.picture.shows_only(sentiment::test::kFirstWindowLuma));

    ::PostMessageW(first, sentiment::test::kOpenNextWindow, 0, 0);
    EXPECT_TRUE(capture.picture.shows_only(sentiment::test::kNextWindowLuma));
    EXPECT_FALSE(::IsWindow(first));

    program.end();
    EXPECT_TRUE(Picture::wait_for([&] { return capture.factories.windows->name().empty(); }));
    EXPECT_TRUE(capture.log.contains("has closed: capturing the monitor again"));
    // the monitor fills the picture, so it isn't what the last window left
    EXPECT_TRUE(Picture::wait_for([&] { return !capture.picture.is_only(sentiment::test::kNextWindowLuma); }));
}

// guards against: a picture or sound that is still captured in standby, a refused window that ends it,
// and a capture that doesn't come back
// expected: black everywhere and no source on either sound's channel, also after a window that is gone
// was asked for; then the window alone with both sounds, and after standby again the monitor
// how: go to standby from a window and back, and look at the frames and at libobs's channels
TEST(TargetCaptureLiveTest, CapturesNothingInStandby)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    const auto has_sound = [](std::uint32_t channel) {
        obs_source_t* source = obs_get_output_source(channel);
        obs_source_release(source);
        return source != nullptr;
    };
    const CaptureTarget standby{.kind = CaptureTarget::Kind::standby};
    Capture capture;
    auto& windows = *capture.factories.windows;
    const WindowProgram program;
    windows.capture(program.target(CaptureTarget::Kind::game));
    ASSERT_TRUE(capture.picture.shows_only(sentiment::test::kFirstWindowLuma));

    windows.capture(standby);
    EXPECT_EQ(windows.target(), standby);
    EXPECT_TRUE(capture.picture.shows_only(kBlack));
    EXPECT_FALSE(has_sound(1));
    EXPECT_FALSE(has_sound(2));
    EXPECT_THROW(windows.capture(CaptureTarget{.kind = CaptureTarget::Kind::game, .window = 1}), EngineError);
    EXPECT_EQ(windows.target(), standby);
    EXPECT_TRUE(capture.picture.stays_black_at_the_edge(500ms));
    EXPECT_FALSE(has_sound(2));

    windows.capture(program.target(CaptureTarget::Kind::game));
    EXPECT_TRUE(capture.picture.shows_only(sentiment::test::kFirstWindowLuma));
    EXPECT_TRUE(has_sound(1));
    EXPECT_TRUE(has_sound(2));

    windows.capture(standby);
    ASSERT_TRUE(capture.picture.shows_only(kBlack));
    windows.capture(std::nullopt);
    EXPECT_EQ(windows.target(), std::nullopt);
    EXPECT_TRUE(Picture::wait_for([&] { return !capture.picture.is_only(kBlack); }));
    EXPECT_TRUE(has_sound(1));
}

// a window target is that one window: another of the same program isn't what was asked for
TEST(TargetCaptureLiveTest, LetsGoOfAWindowWhenItCloses)
{
    SKIP_WITHOUT_INTERACTIVE_DESKTOP();
    Capture capture;
    const WindowProgram program;
    capture.factories.windows->capture(program.target(CaptureTarget::Kind::window));
    EXPECT_TRUE(capture.picture.shows_only(sentiment::test::kFirstWindowLuma));
    ::PostMessageW(program.hwnd(), sentiment::test::kOpenNextWindow, 0, 0);
    EXPECT_TRUE(Picture::wait_for([&] { return capture.factories.windows->name().empty(); }));
}

// guards against: a target that is gone taking the place of what is captured
// expected: refused as an unknown window, and the capture before it goes on
// how: ask for a closed window while another is captured
TEST(TargetCaptureLiveTest, RefusesAWindowThatIsGone)
{
    Capture capture;
    CaptureTarget gone;
    {
        const WindowProgram program;
        gone = program.target(CaptureTarget::Kind::game);
    }
    const WindowProgram program;
    capture.factories.windows->capture(program.target(CaptureTarget::Kind::game));
    try {
        gone.name = "Gone";
        capture.factories.windows->capture(gone);
        FAIL() << "expected a refusal";
    } catch (const EngineError& error) {
        EXPECT_EQ(error.code(), EngineErrc::unknown_window);
    }
    EXPECT_EQ(capture.factories.windows->name(), "Test Game");
    capture.factories.windows->capture(std::nullopt);
    EXPECT_EQ(capture.factories.windows->name(), "");
}

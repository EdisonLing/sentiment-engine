// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"
#include "obs/output.hpp"
#include "obs/target_view.hpp"
#include "platform/process.hpp"
#include "platform/program_window.hpp"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

namespace sentiment::obs {

struct CapturePipeline;

// captures one program's window in place of the monitor, and keeps up with it: it looks at the
// window several times a second and changes the picture when the window is replaced, minimized,
// takes over the screen or closes. nothing is loaded into the program and its memory isn't touched
class TargetCapture : public WindowCapture {
public:
    // changes the pipeline's picture; keeps the pipeline alive as long as it lives
    explicit TargetCapture(std::shared_ptr<CapturePipeline> pipeline);

    // stops looking, and leaves the picture as it is
    ~TargetCapture() override = default;

    TargetCapture(const TargetCapture&) = delete;
    TargetCapture& operator=(const TargetCapture&) = delete;

    // captures this target from now on, or the chosen monitor again, or nothing in standby
    void capture(const std::optional<core::CaptureTarget>& target) override;

    // the target as it was given, also when a game has another window by now
    std::optional<core::CaptureTarget> target() const override;

    // the name the target came with, empty when none is captured
    std::string name() const override;

private:
    // the target and what is known about it
    struct Watched {
        core::CaptureTarget target;
        // the window that is captured now, which for a game may be a later one than the target's
        platform::WindowHandle window = 0;
        // who owned the target's window, to notice when Windows gives its handle to another
        std::uint32_t owner = 0;
        // the program, to know when it ends; empty if Windows won't let us wait for it
        std::optional<platform::ProcessHandle> program;
        TargetView view;
        // the last thing that was shown, for the log
        std::optional<View> shown;
    };

    // captures nothing; the lock must be held
    void enter_standby();

    // the thread's loop: looks at the target while there is one
    void run(std::stop_token stop);

    // looks at the target once and changes the picture to fit; false once the target is gone
    bool look(Watched& watched);

    // whether the window can still be captured as the target's
    static bool is_open(const Watched& watched);

    std::shared_ptr<CapturePipeline> pipeline_;
    // guards the target, which any thread may change
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<Watched> watched_;
    // nothing is captured, and there is no target to watch
    bool standby_ = false;
    // last, so it ends before what it uses goes
    std::jthread thread_;
};

} // namespace sentiment::obs

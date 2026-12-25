// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdarg>
#include <cstdint>
#include <functional>
#include <string_view>

namespace sentiment::obs {

// the picture libobs renders and encodes
struct VideoSettings {
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t fps = 60;

    bool operator==(const VideoSettings&) const = default;
};

// receives every libobs log line with its level (LOG_ERROR to LOG_DEBUG from util/base.h); called
// from any libobs thread, so it must be thread-safe
using LogHandler = std::function<void(int level, std::string_view message)>;

// libobs started and ready for capture: video and audio set up, plugins loaded, and every type
// the engine uses present. libobs is global, so only one may exist per process at a time.
// XXX(win-capture-hook-thread-joined-once): it is also only one per process lifetime, since a
// second start can crash in the win-capture plugin, so what changes while it runs is changed in
// place (see reset_video). construct and destroy it on the same thread, and destroy every libobs object first
class ObsContext {
public:
    // starts libobs; throws std::runtime_error if it can't start or a required type is missing, and
    // std::logic_error if libobs is running or already ran in this process.
    // sets the working directory to the executable's folder, since libobs finds its data and
    // plugins only relative to it (../../data, ../../core). without a log handler, warnings and
    // errors go to stderr
    explicit ObsContext(const VideoSettings& video, LogHandler log = {});

    // shuts libobs down; it destroys and logs any object still alive
    ~ObsContext();

    ObsContext(const ObsContext&) = delete;
    ObsContext& operator=(const ObsContext&) = delete;

    // sets the picture up again with another size or rate, while no output runs. sources stay as
    // they are; encoders made before it can't be used after it, so release them first. throws
    // std::runtime_error if libobs refuses, and then there may be no picture until a call succeeds
    void reset_video(const VideoSettings& video);

    // the picture as it was last set up
    const VideoSettings& video() const { return video_; }

private:
    // forwards a formatted line from libobs to the handler
    static void forward_log(int level, const char* format, va_list args, void* context);

    // shuts libobs down and puts its default log handler back
    void shut_down() noexcept;

    LogHandler log_;
    VideoSettings video_;
};

} // namespace sentiment::obs

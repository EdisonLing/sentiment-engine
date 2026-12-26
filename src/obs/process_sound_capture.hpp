// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

struct obs_source;

namespace sentiment::obs {

// which sound of a process and those it started is captured, on every output device
enum class ProcessSound {
    // theirs alone
    only,
    // everyone else's
    all_but,
};

// whether this Windows can capture sound by process (Windows 10 version 2004 and later). asks
// Windows, so it takes a few milliseconds
bool process_sound_available();

// captures sound by the process that plays it, on a thread of its own, and hands it to a libobs
// source. goes on by itself when the capture ends, as when Windows's audio service restarts, or when
// there is another process to capture
class ProcessSoundCapture {
public:
    // names the process to capture, given the one captured now; empty while there is none. called
    // from the capture's thread, every few seconds
    using FindProcess = std::function<std::optional<std::uint32_t>(std::optional<std::uint32_t> current)>;

    // starts capturing; the source must outlive this. what says in the log which sound it is
    ProcessSoundCapture(obs_source* source, std::string what, ProcessSound sound, FindProcess find);

    // stops and waits for the thread
    ~ProcessSoundCapture();

    ProcessSoundCapture(const ProcessSoundCapture&) = delete;
    ProcessSoundCapture& operator=(const ProcessSoundCapture&) = delete;

private:
    class Worker;
    std::unique_ptr<Worker> worker_;
};

} // namespace sentiment::obs

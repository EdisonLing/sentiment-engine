// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct obs_source;

namespace sentiment::obs {

// which sound of a process and those it started itself is captured, on every output device. Windows
// leaves out what those start in turn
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
// source, that of several processes added up. goes on by itself when a capture ends, as when Windows's
// audio service restarts, or when there are other processes to capture
class ProcessSoundCapture {
public:
    // names the processes to capture, none twice, given what it named the last time; empty while there
    // are none. called from the capture's thread, every few seconds. of more than SoundMixer takes the
    // first ones are captured
    using FindProcesses = std::function<std::vector<std::uint32_t>(const std::vector<std::uint32_t>& current)>;

    // starts capturing; the source must outlive this. what says in the log which sound it is
    ProcessSoundCapture(obs_source* source, std::string what, ProcessSound sound, FindProcesses find);

    // stops and waits for the thread
    ~ProcessSoundCapture();

    ProcessSoundCapture(const ProcessSoundCapture&) = delete;
    ProcessSoundCapture& operator=(const ProcessSoundCapture&) = delete;

private:
    class Worker;
    std::unique_ptr<Worker> worker_;
};

} // namespace sentiment::obs

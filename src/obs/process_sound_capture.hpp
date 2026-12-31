// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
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

// what to capture: for only, the processes, none twice; for all_but, the one to leave out
struct WantedSound {
    ProcessSound sound = ProcessSound::only;
    std::vector<std::uint32_t> processes;

    bool operator==(const WantedSound&) const = default;
};

// how a ProcessSoundCapture knows what to capture. called from a thread of its own, so it may take its
// time: what is captured already goes on
struct SoundChoice {
    // says it anew, every few moments; no processes while there is nothing. of more than SoundMixer takes
    // the first ones are captured
    std::function<WantedSound()> find;
    // how long until it is asked again
    std::chrono::milliseconds look_delay{2000};
    // told of a process that Windows refuses to capture again and again while it captures others; may be
    // empty
    std::function<void(std::uint32_t process_id)> refused;
};

// captures sound by the process that plays it, on threads of its own, and hands it to a libobs
// source, that of several processes added up. goes on by itself when a capture ends, as when Windows's
// audio service restarts, or when there are other processes to capture
class ProcessSoundCapture {
public:
    // starts capturing; the source must outlive this. what says in the log which sound it is
    ProcessSoundCapture(obs_source* source, std::string what, SoundChoice choice);

    // stops and waits for the threads
    ~ProcessSoundCapture();

    ProcessSoundCapture(const ProcessSoundCapture&) = delete;
    ProcessSoundCapture& operator=(const ProcessSoundCapture&) = delete;

private:
    class Worker;
    std::unique_ptr<Worker> worker_;
};

} // namespace sentiment::obs

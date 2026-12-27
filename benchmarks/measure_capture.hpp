// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "capture_measurement.hpp"

#include <chrono>
#include <filesystem>
#include <string>

namespace sentiment::benchmark {

// where and how long to measure
struct MeasureSettings {
    std::string monitor_id;
    std::chrono::seconds buffer{30};
    // the clips go here, and are deleted as soon as they were measured
    std::filesystem::path clip_directory;
};

// how long measure_capture takes at most: longer, and it hangs
std::chrono::seconds longest_measurement(std::chrono::seconds buffer);

// records the monitor with the engine's own capture, encoders and replay buffer, without any sound,
// and says what it cost. starts libobs, which a process can do only once. a failure is in the result
Measurement measure_capture(const Picture& picture, const MeasureSettings& settings);

} // namespace sentiment::benchmark

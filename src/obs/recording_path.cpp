// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/recording_path.hpp"

#include <iomanip>
#include <sstream>
#include <string>

namespace sentiment::obs {

// the time is written with "-" in place of ":", which file names can't hold
std::filesystem::path unique_recording_path(const std::filesystem::path& directory, const std::tm& local_time)
{
    std::filesystem::create_directories(directory);

    std::ostringstream name;
    name << std::put_time(&local_time, "%Y-%m-%d %H-%M-%S");

    std::filesystem::path path = directory / (name.str() + ".mp4");
    for (int copy = 2; std::filesystem::exists(path); ++copy) {
        path = directory / (name.str() + " (" + std::to_string(copy) + ").mp4");
    }
    return path;
}

} // namespace sentiment::obs

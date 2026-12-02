// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <ctime>
#include <filesystem>

namespace sentiment::obs {

// the file for a recording that starts at local_time: "<directory>/2026-12-02 14-05-09.mp4", with
// " (2)", " (3)" and so on added to the name when a file of that name exists. creates the
// directory if it is missing; throws std::filesystem::filesystem_error if it can't
std::filesystem::path unique_recording_path(const std::filesystem::path& directory, const std::tm& local_time);

} // namespace sentiment::obs

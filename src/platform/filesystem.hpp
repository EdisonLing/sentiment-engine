// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>

namespace sentiment::platform {

// this user's local app data folder (%LOCALAPPDATA%), readable only by this user
std::filesystem::path local_app_data_dir();

// this user's videos folder (%USERPROFILE%\Videos, or where the user moved it), which may not exist
// yet
std::filesystem::path videos_dir();

// moves from onto to in one step, replacing to; readers see the old file or the new one,
// never a partial write; retries briefly while another program has to open, then throws
void replace_file(const std::filesystem::path& from, const std::filesystem::path& to);

} // namespace sentiment::platform

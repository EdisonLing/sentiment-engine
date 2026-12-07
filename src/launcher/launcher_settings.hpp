// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>

namespace sentiment::launcher {

// what the user chose in the launcher's menu that the launcher itself has to remember
struct LauncherSettings {
    // the overlay draws lines around the screen when clipping starts
    bool border_animation = false;
    // the overlay shows in clips and recordings
    bool overlay_in_recordings = false;

    bool operator==(const LauncherSettings&) const = default;
};

// the settings in the file; the defaults if there is none or it can't be used, as a launcher
// that doesn't start over a decoration would be worse. never throws for the file's content
LauncherSettings load_launcher_settings(const std::filesystem::path& file);

// writes them, creating the folder. throws a std::exception if it can't
void save_launcher_settings(const std::filesystem::path& file, const LauncherSettings& settings);

} // namespace sentiment::launcher

// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace sentiment::launcher {

// a corner of the monitor the overlay can sit in
struct OverlayCorner {
    // what the settings file and the overlay's --corner call it
    const char* name;
    // what the menu calls it
    const wchar_t* label;
};

// the corners the overlay takes, in the order the menu lists them; the first is the default
inline constexpr std::array<OverlayCorner, 4> kOverlayCorners{{
    {"top-left", L"Top left"},
    {"top-right", L"Top right"},
    {"bottom-left", L"Bottom left"},
    {"bottom-right", L"Bottom right"},
}};

// what the user chose in the launcher's menu that the launcher itself has to remember
struct LauncherSettings {
    // the overlay draws lines around the screen when the engine starts and closes
    bool border_animation = false;
    // the overlay shows in clips and recordings
    bool overlay_in_recordings = false;
    // the corner the overlay sits in, one of the names in kOverlayCorners
    std::string overlay_corner = kOverlayCorners.front().name;
    // the overlay shows its dot only while recording
    bool overlay_quiet = false;

    bool operator==(const LauncherSettings&) const = default;
};

// the settings in the file; the defaults if there is none or it can't be used, as a launcher
// that doesn't start over a decoration would be worse. never throws for the file's content
LauncherSettings load_launcher_settings(const std::filesystem::path& file);

// takes over the settings in the file if it was written since seen, as other programs may change it
// while the launcher runs; true if that changed any. a file that is missing or can't be used changes
// nothing and is tried again on the next call. seen is the time of the last file read, kept by the
// caller between calls and starting at its default
bool refresh_launcher_settings(const std::filesystem::path& file, LauncherSettings& settings,
                               std::filesystem::file_time_type& seen);

// writes them, creating the folder. throws a std::exception if it can't
void save_launcher_settings(const std::filesystem::path& file, const LauncherSettings& settings);

// the folder the engine saves clips in: the one its settings file (engine_config) names, or the
// engine's default under the user's videos folder if there is no file or it names none. throws
// std::runtime_error for a file the engine wouldn't take the folder from
std::filesystem::path load_clip_directory(const std::filesystem::path& engine_config,
                                          const std::filesystem::path& videos_directory);

// the command line that gives the overlay these settings
std::vector<std::wstring> overlay_arguments(const LauncherSettings& settings);

} // namespace sentiment::launcher

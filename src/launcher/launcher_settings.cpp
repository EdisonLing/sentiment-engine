// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_settings.hpp"

#include "platform/filesystem.hpp"

#include <boost/json.hpp>

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace json = boost::json;

namespace sentiment::launcher {

// anything unexpected reads as the default
LauncherSettings load_launcher_settings(const std::filesystem::path& file)
{
    LauncherSettings settings;
    std::ifstream input{file, std::ios::binary};
    const std::string text{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    boost::system::error_code error;
    const json::value value = json::parse(text, error);
    if (!error && value.is_object()) {
        const json::value* animation = value.as_object().if_contains("start_animation");
        settings.border_animation =
            animation != nullptr && animation->is_string() && animation->get_string() == "border";
        const json::value* recordings = value.as_object().if_contains("overlay_in_recordings");
        settings.overlay_in_recordings = recordings != nullptr && recordings->is_bool() && recordings->get_bool();
        const json::value* corner = value.as_object().if_contains("overlay_corner");
        for (const OverlayCorner& known : kOverlayCorners) {
            if (corner != nullptr && corner->is_string() && corner->get_string() == known.name) {
                settings.overlay_corner = known.name;
            }
        }
        const json::value* quiet = value.as_object().if_contains("overlay_quiet");
        settings.overlay_quiet = quiet != nullptr && quiet->is_bool() && quiet->get_bool();
    }
    return settings;
}

// swapped in whole, so a reader never sees half a file
void save_launcher_settings(const std::filesystem::path& file, const LauncherSettings& settings)
{
    std::filesystem::create_directories(file.parent_path());
    const json::object object{{"start_animation", settings.border_animation ? "border" : "off"},
                              {"overlay_in_recordings", settings.overlay_in_recordings},
                              {"overlay_corner", settings.overlay_corner},
                              {"overlay_quiet", settings.overlay_quiet}};
    std::filesystem::path temporary = file;
    temporary += ".tmp";
    std::ofstream output{temporary, std::ios::binary};
    output << json::serialize(object) << '\n';
    output.close();
    if (!output) {
        throw std::runtime_error{"can't write " + temporary.filename().string()};
    }
    platform::replace_file(temporary, file);
}

// the corner is always named, so the menu's mark holds whatever the overlay's own default is
std::vector<std::wstring> overlay_arguments(const LauncherSettings& settings)
{
    // the names are plain ASCII
    std::vector<std::wstring> arguments{
        L"--corner", std::wstring{settings.overlay_corner.begin(), settings.overlay_corner.end()}};
    if (settings.overlay_quiet) {
        arguments.push_back(L"--quiet");
    }
    if (settings.border_animation) {
        arguments.insert(arguments.end(), {L"--start-animation", L"border"});
    }
    if (settings.overlay_in_recordings) {
        arguments.push_back(L"--capturable");
    }
    return arguments;
}

} // namespace sentiment::launcher

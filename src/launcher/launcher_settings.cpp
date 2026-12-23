// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_settings.hpp"

#include "platform/filesystem.hpp"

#include <boost/json.hpp>

#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

namespace json = boost::json;

namespace sentiment::launcher {

namespace {

// the settings in the file, with the default for each one that is missing or unexpected; nullopt if
// the file is missing or isn't a json object
std::optional<LauncherSettings> read_settings(const std::filesystem::path& file)
{
    LauncherSettings settings;
    std::ifstream input{file, std::ios::binary};
    const std::string text{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    boost::system::error_code error;
    const json::value value = json::parse(text, error);
    if (error || !value.is_object()) {
        return std::nullopt;
    }
    const json::value* animation = value.as_object().if_contains("start_animation");
    settings.border_animation = animation != nullptr && animation->is_string() && animation->get_string() == "border";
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
    return settings;
}

} // namespace

// anything unexpected reads as the default
LauncherSettings load_launcher_settings(const std::filesystem::path& file)
{
    return read_settings(file).value_or(LauncherSettings{});
}

// the time is looked at before the content, so a file swapped in between is read again next time.
// an unchanged file isn't opened: that could get in the way of the program replacing it
bool refresh_launcher_settings(const std::filesystem::path& file, LauncherSettings& settings,
                               std::filesystem::file_time_type& seen)
{
    std::error_code error;
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(file, error);
    if (error || written == seen) {
        return false;
    }
    const std::optional<LauncherSettings> latest = read_settings(file);
    if (!latest) {
        return false;
    }
    seen = written;
    if (*latest == settings) {
        return false;
    }
    settings = *latest;
    return true;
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

// read here because the launcher may not use the engine's config code, which brings libobs with it.
// the default matches config::default_config
std::filesystem::path load_clip_directory(const std::filesystem::path& engine_config,
                                          const std::filesystem::path& videos_directory)
{
    const std::filesystem::path standard = videos_directory / "Sentiment" / "Clips";
    // the engine writes the file on its first start
    if (!std::filesystem::exists(engine_config)) {
        return standard;
    }
    std::ifstream input{engine_config, std::ios::binary};
    if (!input) {
        throw std::runtime_error{"can't read the settings file"};
    }
    const std::string text{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    boost::system::error_code error;
    const json::value value = json::parse(text, error);
    if (error || !value.is_object()) {
        throw std::runtime_error{"the settings file is not valid json"};
    }
    const json::value* directory = value.as_object().if_contains("clip_directory");
    if (directory == nullptr) {
        return standard;
    }
    std::filesystem::path path;
    if (directory->is_string()) {
        const json::string& name = directory->get_string();
        path = std::u8string{reinterpret_cast<const char8_t*>(name.data()), name.size()};
    }
    if (!path.is_absolute()) {
        throw std::runtime_error{"\"clip_directory\" in the settings file must be an absolute path"};
    }
    return path;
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

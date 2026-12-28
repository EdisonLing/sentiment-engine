// SPDX-License-Identifier: GPL-2.0-or-later

#include "config/engine_config.hpp"

#include "core/picture_size.hpp"
#include "obs/audio_mixes.hpp"
#include "platform/filesystem.hpp"
#include "platform/hotkey.hpp"
#include "platform/processes.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace json = boost::json;

namespace sentiment::config {

namespace {

// the keys of the file, in the order they are written
constexpr const char* kKeys[] = {
    "clip_directory",       "recordings_directory", "buffer_length_seconds", "video_bitrate_kbps",
    "audio_bitrate_kbps",   "separate_audio_tracks", "app_audio_tracks",     "output_width",         "output_height",
    "output_size_follows_monitor", "fps",
    "monitor_index",        "monitor_id",            "desktop_audio_device_id", "microphone_device_id",  "microphone_noise_reduction", "missing_video",
    "black_video_files",    "disabled_encoder_vendors", "auto_arm",          "save_clip_hotkey",
    "save_sound",
};

// the longest replay buffer: it is held in memory, and a clip can't be longer than it
constexpr std::int64_t kMaxBufferSeconds = 600;

// the longest video or audio bitrate (kbps) that a typo is more likely than a wish
constexpr std::int64_t kMaxBitrateKbps = 200000;

// the highest frame rate a monitor delivers
constexpr std::int64_t kMaxFps = 240;

// the most monitors libobs could list
constexpr std::int64_t kMaxMonitorIndex = 63;

// a path as the UTF-8 text the file holds
std::string path_text(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return std::string{reinterpret_cast<const char*>(text.data()), text.size()};
}

// the path a UTF-8 text names
std::filesystem::path text_path(const std::string& text)
{
    return std::filesystem::path{std::u8string{reinterpret_cast<const char8_t*>(text.data()), text.size()}};
}

// throws a ConfigError that names the key
[[noreturn]] void fail(const char* key, const std::string& problem)
{
    throw ConfigError{std::string{"\""} + key + "\": " + problem};
}

// the value as a string, or a ConfigError for the key
std::string read_string(const char* key, const json::value& value)
{
    if (!value.is_string()) {
        fail(key, "must be text");
    }
    return std::string{value.as_string().c_str(), value.as_string().size()};
}

// the value as a folder: text naming an absolute path
std::filesystem::path read_directory(const char* key, const json::value& value)
{
    const std::string text = read_string(key, value);
    const std::filesystem::path path = text_path(text);
    if (text.empty() || !path.is_absolute()) {
        fail(key, "must be an absolute path such as C:\\Videos\\Clips");
    }
    return path;
}

// the value as a whole number from min to max
std::int64_t read_number(const char* key, const json::value& value, std::int64_t min, std::int64_t max)
{
    if (!value.is_int64() && !value.is_uint64()) {
        fail(key, "must be a whole number");
    }
    const std::int64_t number = value.is_int64() ? value.as_int64() : std::int64_t{max} + 1;
    if (number < min || number > max) {
        fail(key, "must be from " + std::to_string(min) + " to " + std::to_string(max));
    }
    return number;
}

// the value as an even whole number from the smallest picture side to max; video formats store
// colour for pairs of pixels
std::int64_t read_even(const char* key, const json::value& value, std::int64_t max)
{
    const std::int64_t number = read_number(key, value, core::kMinPictureSide, max);
    if (number % 2 != 0) {
        fail(key, "must be an even number");
    }
    return number;
}

// the value as a true or false
bool read_bool(const char* key, const json::value& value)
{
    if (!value.is_bool()) {
        fail(key, "must be true or false");
    }
    return value.as_bool();
}

// the value as one of the names, returned as its position in the list
std::size_t read_choice(const char* key, const json::value& value, std::initializer_list<const char*> names)
{
    const std::string text = read_string(key, value);
    std::size_t index = 0;
    std::string allowed;
    for (const char* name : names) {
        if (text == name) {
            return index;
        }
        allowed += (index == 0 ? "" : ", ") + std::string{"\""} + name + "\"";
        ++index;
    }
    fail(key, "must be one of " + allowed);
}

// the encoder vendors a list of names stands for, each at most once
std::vector<obs::EncoderVendor> read_vendors(const char* key, const json::value& value)
{
    if (!value.is_array()) {
        fail(key, "must be a list such as [\"nvidia\", \"amd\", \"intel\"]");
    }
    std::vector<obs::EncoderVendor> vendors;
    for (const json::value& item : value.as_array()) {
        const auto vendor = static_cast<obs::EncoderVendor>(read_choice(key, item, {"nvidia", "amd", "intel"}));
        if (std::find(vendors.begin(), vendors.end(), vendor) == vendors.end()) {
            vendors.push_back(vendor);
        }
    }
    return vendors;
}

// the file names of the programs with an audio track of their own. a name with a folder, or without
// .exe, would never be found and leave a silent track, so it is refused
std::vector<std::string> read_programs(const char* key, const json::value& value)
{
    constexpr std::string_view kExtension = ".exe";
    if (!value.is_array() || value.as_array().size() > obs::kMaxAppTracks) {
        fail(key, "must be a list of up to " + std::to_string(obs::kMaxAppTracks) + " programs");
    }
    std::vector<std::string> programs;
    for (const json::value& item : value.as_array()) {
        const std::string program = item.is_string() ? json::value_to<std::string>(item) : std::string{};
        const bool file_name = std::none_of(program.begin(), program.end(), [](char c) {
            return static_cast<unsigned char>(c) < 0x20 || std::string_view{R"(<>:"/\|?*)"}.find(c) != std::string_view::npos;
        });
        if (!file_name || program.size() <= kExtension.size() ||
            !platform::same_program_name(std::string_view{program}.substr(program.size() - kExtension.size()), kExtension)) {
            fail(key, "must hold the file names of programs, such as \"Discord.exe\", without a folder");
        }
        for (const std::string& other : programs) {
            if (platform::same_program_name(program, other)) {
                fail(key, "names \"" + program + "\" twice");
            }
        }
        programs.push_back(program);
    }
    return programs;
}

// the names of the vendors, in the order of the enum
constexpr const char* kVendorNames[] = {"nvidia", "amd", "intel"};

// the names of the save sounds, in the order of the enum
constexpr const char* kSaveSoundNames[] = {"off", "chime", "pop", "bell", "shutter"};

// the json for the config, every key in order
json::object config_to_json(const EngineConfig& config)
{
    json::array vendors;
    for (const obs::EncoderVendor vendor : config.libobs.encoder.disabled_vendors) {
        vendors.emplace_back(kVendorNames[static_cast<std::size_t>(vendor)]);
    }
    json::object object;
    object["clip_directory"] = path_text(config.libobs.clip_directory);
    object["recordings_directory"] = path_text(config.recordings_directory);
    object["buffer_length_seconds"] = config.libobs.buffer_length.count();
    object["video_bitrate_kbps"] = config.libobs.encoder.video_bitrate_kbps;
    object["audio_bitrate_kbps"] = config.libobs.encoder.audio_bitrate_kbps;
    object["separate_audio_tracks"] = config.libobs.encoder.separate_audio_tracks;
    object["app_audio_tracks"] = json::array(config.libobs.encoder.app_audio_tracks.begin(),
                                            config.libobs.encoder.app_audio_tracks.end());
    object["output_width"] = config.video.width;
    object["output_height"] = config.video.height;
    object["output_size_follows_monitor"] = config.output_size_follows_monitor;
    object["fps"] = config.video.fps;
    object["monitor_index"] = config.libobs.capture.monitor_index;
    object["monitor_id"] = config.libobs.capture.monitor_id;
    object["desktop_audio_device_id"] = config.libobs.capture.desktop_audio_device_id;
    object["microphone_device_id"] = config.libobs.capture.microphone_device_id;
    object["microphone_noise_reduction"] = config.libobs.capture.microphone_noise_reduction;
    object["missing_video"] = config.libobs.capture.missing_video == obs::MissingVideo::fail ? "fail" : "black_video";
    object["black_video_files"] =
        config.libobs.capture.black_video_files == obs::BlackVideoFiles::keep ? "keep" : "extract_audio";
    object["disabled_encoder_vendors"] = std::move(vendors);
    object["auto_arm"] = config.auto_arm;
    object["save_clip_hotkey"] = config.save_clip_hotkey;
    object["save_sound"] = kSaveSoundNames[static_cast<std::size_t>(config.save_sound)];
    return object;
}

// writes the json with one key per line and the lists on one line, so a person can edit it
std::string pretty(const json::object& object)
{
    std::string text = "{\n";
    std::size_t index = 0;
    for (const auto& [key, value] : object) {
        text += "  \"" + std::string{key} + "\": " + json::serialize(value);
        text += ++index < object.size() ? ",\n" : "\n";
    }
    return text + "}\n";
}

// writes the text to a temporary file beside the target and swaps it in, so a crash never leaves
// a half-written config
void write_file_atomically(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::filesystem::path temp = path;
    temp += ".tmp";
    try {
        std::ofstream file{temp, std::ios::binary};
        file << text;
        file.close();
        if (!file) {
            throw std::filesystem::filesystem_error{"cannot write the config file", temp,
                                                    std::make_error_code(std::errc::io_error)};
        }
        platform::replace_file(temp, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        throw;
    }
}

// the whole text of the config file
std::string read_file(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        throw std::filesystem::filesystem_error{"cannot open the config file", path,
                                                std::make_error_code(std::errc::permission_denied)};
    }
    return std::string{std::istreambuf_iterator<char>{file}, {}};
}

} // namespace

// both folders sit under one "Sentiment" folder, so everything the engine writes is in one place
EngineConfig default_config(const std::filesystem::path& videos_directory)
{
    EngineConfig config;
    config.libobs.clip_directory = videos_directory / "Sentiment" / "Clips";
    config.recordings_directory = videos_directory / "Sentiment" / "Recordings";
    return config;
}

// next to the discovery file
std::filesystem::path default_config_path()
{
#ifdef SENTIMENT_DEV_BUILD
    constexpr const char* kFileName = "engine-config-dev.json";
#else
    constexpr const char* kFileName = "engine-config.json";
#endif
    return platform::local_app_data_dir() / "Sentiment" / kFileName;
}

// every key is checked as it is read, so the error names the one that is wrong
EngineConfig parse_config(std::string_view text, const EngineConfig& defaults)
{
    boost::system::error_code error;
    const json::value root = json::parse(text, error);
    if (error) {
        throw ConfigError{"not valid json: " + error.message()};
    }
    if (!root.is_object()) {
        throw ConfigError{"the file must hold one json object"};
    }

    EngineConfig config = defaults;
    for (const auto& [key, value] : root.as_object()) {
        const std::string name{key};
        if (name == "clip_directory") {
            config.libobs.clip_directory = read_directory("clip_directory", value);
        } else if (name == "recordings_directory") {
            config.recordings_directory = read_directory("recordings_directory", value);
        } else if (name == "buffer_length_seconds") {
            config.libobs.buffer_length =
                std::chrono::seconds{read_number("buffer_length_seconds", value, 1, kMaxBufferSeconds)};
        } else if (name == "video_bitrate_kbps") {
            config.libobs.encoder.video_bitrate_kbps =
                static_cast<std::uint32_t>(read_number("video_bitrate_kbps", value, 1, kMaxBitrateKbps));
        } else if (name == "audio_bitrate_kbps") {
            config.libobs.encoder.audio_bitrate_kbps =
                static_cast<std::uint32_t>(read_number("audio_bitrate_kbps", value, 1, kMaxBitrateKbps));
        } else if (name == "separate_audio_tracks") {
            config.libobs.encoder.separate_audio_tracks = read_bool("separate_audio_tracks", value);
        } else if (name == "app_audio_tracks") {
            config.libobs.encoder.app_audio_tracks = read_programs("app_audio_tracks", value);
        } else if (name == "output_width") {
            config.video.width = static_cast<std::uint32_t>(read_even("output_width", value, core::kMaxPictureWidth));
        } else if (name == "output_height") {
            config.video.height = static_cast<std::uint32_t>(read_even("output_height", value, core::kMaxPictureHeight));
        } else if (name == "output_size_follows_monitor") {
            config.output_size_follows_monitor = read_bool("output_size_follows_monitor", value);
        } else if (name == "fps") {
            config.video.fps = static_cast<std::uint32_t>(read_number("fps", value, 1, kMaxFps));
        } else if (name == "monitor_index") {
            config.libobs.capture.monitor_index =
                static_cast<std::size_t>(read_number("monitor_index", value, 0, kMaxMonitorIndex));
        } else if (name == "monitor_id") {
            config.libobs.capture.monitor_id = read_string("monitor_id", value);
        } else if (name == "desktop_audio_device_id") {
            config.libobs.capture.desktop_audio_device_id = read_string("desktop_audio_device_id", value);
        } else if (name == "microphone_device_id") {
            config.libobs.capture.microphone_device_id = read_string("microphone_device_id", value);
        } else if (name == "microphone_noise_reduction") {
            config.libobs.capture.microphone_noise_reduction = read_bool("microphone_noise_reduction", value);
        } else if (name == "missing_video") {
            config.libobs.capture.missing_video =
                static_cast<obs::MissingVideo>(read_choice("missing_video", value, {"fail", "black_video"}));
        } else if (name == "black_video_files") {
            config.libobs.capture.black_video_files =
                static_cast<obs::BlackVideoFiles>(read_choice("black_video_files", value, {"keep", "extract_audio"}));
        } else if (name == "disabled_encoder_vendors") {
            config.libobs.encoder.disabled_vendors = read_vendors("disabled_encoder_vendors", value);
        } else if (name == "auto_arm") {
            config.auto_arm = read_bool("auto_arm", value);
        } else if (name == "save_clip_hotkey") {
            config.save_clip_hotkey = read_string("save_clip_hotkey", value);
            try {
                platform::parse_hotkey(config.save_clip_hotkey);
            } catch (const std::invalid_argument& problem) {
                fail("save_clip_hotkey", problem.what());
            }
        } else if (name == "save_sound") {
            config.save_sound = static_cast<core::SaveSound>(
                read_choice("save_sound", value, {"off", "chime", "pop", "bell", "shutter"}));
        } else {
            std::string known;
            for (const char* candidate : kKeys) {
                known += (known.empty() ? "" : ", ") + std::string{candidate};
            }
            // NOLINTNEXTLINE(performance-inefficient-string-concatenation): thrown once, it ends the loop
            throw ConfigError{"unknown key \"" + name + "\" (the keys are " + known + ")"};
        }
    }
    return config;
}

// the keys follow the order of kKeys
std::string config_to_text(const EngineConfig& config)
{
    return pretty(config_to_json(config));
}

// compared as the file would hold them, so a new key is never forgotten here
std::vector<std::string> changed_keys(const EngineConfig& before, const EngineConfig& after)
{
    const json::object old_values = config_to_json(before);
    std::vector<std::string> keys;
    for (const auto& [key, value] : config_to_json(after)) {
        if (value != old_values.at(key)) {
            keys.emplace_back(key);
        }
    }
    return keys;
}

namespace {

// the file is checked as the engine would read it, then only the one key is changed
void save_key(const std::filesystem::path& path, const char* key, const std::string& value)
{
    const std::string text = read_file(path);
    try {
        parse_config(text, EngineConfig{});
    } catch (const ConfigError& problem) {
        throw ConfigError{path_text(path) + ": " + problem.what()};
    }
    json::object object = json::parse(text).as_object();
    object[key] = value;
    write_file_atomically(path, pretty(object));
}

} // namespace

// the monitor's key
void save_monitor_id(const std::filesystem::path& path, const std::string& monitor_id)
{
    save_key(path, "monitor_id", monitor_id);
}

// the key of the kind
void save_audio_device_id(const std::filesystem::path& path, core::AudioKind kind, const std::string& device_id)
{
    save_key(path, kind == core::AudioKind::desktop ? "desktop_audio_device_id" : "microphone_device_id", device_id);
}

// a file that is missing is created from the defaults; one that exists is never overwritten
EngineConfig load_or_create_config(const std::filesystem::path& path, const EngineConfig& defaults)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        write_file_atomically(path, config_to_text(defaults));
        return defaults;
    }
    const std::string text = read_file(path);
    try {
        return parse_config(text, defaults);
    } catch (const ConfigError& problem) {
        throw ConfigError{path_text(path) + ": " + problem.what()};
    }
}

} // namespace sentiment::config

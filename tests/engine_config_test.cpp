// SPDX-License-Identifier: GPL-2.0-or-later

#include "config/engine_config.hpp"

#include "platform/filesystem.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::config::ConfigError;
using sentiment::config::config_to_text;
using sentiment::config::default_config;
using sentiment::config::EngineConfig;
using sentiment::config::load_or_create_config;
using sentiment::config::parse_config;
using sentiment::obs::BlackVideoFiles;
using sentiment::obs::EncoderVendor;
using sentiment::obs::MissingVideo;
using sentiment::test::TempDirectory;

// the defaults every test starts from, under a made-up videos folder
EngineConfig defaults()
{
    return default_config("C:\\Users\\someone\\Videos");
}

// the message of the ConfigError that parsing the text throws, or nothing if it doesn't throw
std::optional<std::string> parse_error(const std::string& text)
{
    try {
        parse_config(text, defaults());
    } catch (const ConfigError& error) {
        return error.what();
    }
    return std::nullopt;
}

// reads a whole file
std::string read_text(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, {}};
}

TEST(EngineConfigTest, DefaultsPutFilesUnderTheVideosFolder)
{
    const EngineConfig config = defaults();
    EXPECT_EQ(config.libobs.clip_directory, std::filesystem::path{"C:\\Users\\someone\\Videos\\Sentiment\\Clips"});
    EXPECT_EQ(config.recordings_directory,
              std::filesystem::path{"C:\\Users\\someone\\Videos\\Sentiment\\Recordings"});
    EXPECT_EQ(config.libobs.buffer_length, 30s);
    EXPECT_EQ(config.video.width, 1920u);
    EXPECT_EQ(config.video.height, 1080u);
    EXPECT_EQ(config.video.fps, 60u);
    EXPECT_FALSE(config.output_size_follows_monitor);
    EXPECT_TRUE(config.libobs.encoder.separate_audio_tracks);
    EXPECT_TRUE(config.libobs.encoder.app_audio_tracks.empty());
    EXPECT_FALSE(config.libobs.capture.microphone_noise_reduction);
    EXPECT_EQ(config.libobs.capture.missing_video, MissingVideo::fail);
    EXPECT_TRUE(config.auto_arm);
    EXPECT_EQ(config.save_clip_hotkey, "ctrl+alt+f10");
    EXPECT_EQ(config.save_sound, sentiment::core::SaveSound::off);
}

TEST(EngineConfigTest, ReadsEveryKey)
{
    const EngineConfig config = parse_config(R"({
        "clip_directory": "D:\\Clips",
        "recordings_directory": "D:\\Recordings",
        "buffer_length_seconds": 45,
        "video_bitrate_kbps": 12000,
        "audio_bitrate_kbps": 192,
        "separate_audio_tracks": false,
        "app_audio_tracks": ["Discord.exe", "Spotify.EXE"],
        "output_width": 3840,
        "output_height": 2160,
        "output_size_follows_monitor": true,
        "fps": 120,
        "monitor_index": 2,
        "monitor_id": "\\\\?\\DISPLAY#ABC",
        "desktop_audio_device_id": "speakers",
        "microphone_device_id": "abc",
        "microphone_noise_reduction": true,
        "missing_video": "black_video",
        "black_video_files": "extract_audio",
        "disabled_encoder_vendors": ["nvidia", "intel"],
        "auto_arm": false,
        "save_clip_hotkey": "ctrl+shift+f9",
        "save_sound": "chime"
    })",
                                             defaults());

    EXPECT_EQ(config.libobs.clip_directory, std::filesystem::path{"D:\\Clips"});
    EXPECT_EQ(config.recordings_directory, std::filesystem::path{"D:\\Recordings"});
    EXPECT_EQ(config.libobs.buffer_length, 45s);
    EXPECT_EQ(config.libobs.encoder.video_bitrate_kbps, 12000u);
    EXPECT_EQ(config.libobs.encoder.audio_bitrate_kbps, 192u);
    EXPECT_FALSE(config.libobs.encoder.separate_audio_tracks);
    EXPECT_EQ(config.libobs.encoder.app_audio_tracks, (std::vector<std::string>{"Discord.exe", "Spotify.EXE"}));
    EXPECT_EQ(config.video.width, 3840u);
    EXPECT_EQ(config.video.height, 2160u);
    EXPECT_TRUE(config.output_size_follows_monitor);
    EXPECT_EQ(config.video.fps, 120u);
    EXPECT_EQ(config.libobs.capture.monitor_index, 2u);
    EXPECT_EQ(config.libobs.capture.monitor_id, R"(\\?\DISPLAY#ABC)");
    EXPECT_EQ(config.libobs.capture.desktop_audio_device_id, "speakers");
    EXPECT_EQ(config.libobs.capture.microphone_device_id, "abc");
    EXPECT_TRUE(config.libobs.capture.microphone_noise_reduction);
    EXPECT_EQ(config.libobs.capture.missing_video, MissingVideo::black_video);
    EXPECT_EQ(config.libobs.capture.black_video_files, BlackVideoFiles::extract_audio);
    EXPECT_EQ(config.libobs.encoder.disabled_vendors, (std::vector{EncoderVendor::nvidia, EncoderVendor::intel}));
    EXPECT_FALSE(config.auto_arm);
    EXPECT_EQ(config.save_clip_hotkey, "ctrl+shift+f9");
    EXPECT_EQ(config.save_sound, sentiment::core::SaveSound::chime);
}

TEST(EngineConfigTest, KeysLeftOutKeepTheDefaults)
{
    const EngineConfig config = parse_config(R"({"buffer_length_seconds": 10})", defaults());
    EXPECT_EQ(config.libobs.buffer_length, 10s);
    EXPECT_EQ(config.libobs.clip_directory, defaults().libobs.clip_directory);
    EXPECT_TRUE(config.auto_arm);

    EXPECT_EQ(config_to_text(parse_config("{}", defaults())), config_to_text(defaults()));
}

// guards against: a setting that is written but read back differently (an enum off by one, a
// folder with non-ASCII letters mangled by the code page), so saving the config changes it
// expected: reading the text of a config gives the same config, for one that sets every key to a
// non-default value, with a vendor list in an order other than the enum's, and for the defaults
// how: compares the text of the config after a round trip with the text before it
TEST(EngineConfigTest, WritingAndReadingBackChangesNothing)
{
    EngineConfig config = defaults();
    config.libobs.clip_directory = std::filesystem::path{u8"D:\\Clips\u00e9 \u30af\u30ea\u30c3\u30d7"};
    config.recordings_directory = "D:\\Rec";
    config.libobs.buffer_length = 90s;
    config.libobs.encoder.video_bitrate_kbps = 5000;
    config.libobs.encoder.audio_bitrate_kbps = 96;
    config.libobs.encoder.separate_audio_tracks = false;
    config.libobs.encoder.app_audio_tracks = {"b.exe", "a.exe"};
    config.video = {2560, 1440, 144};
    config.output_size_follows_monitor = true;
    config.libobs.encoder.disabled_vendors = {EncoderVendor::intel, EncoderVendor::amd};
    config.libobs.capture.monitor_index = 1;
    config.libobs.capture.monitor_id = R"(\\?\DISPLAY#XYZ)";
    config.libobs.capture.microphone_device_id = "";
    config.libobs.capture.microphone_noise_reduction = true;
    config.libobs.capture.missing_video = MissingVideo::black_video;
    config.libobs.capture.black_video_files = BlackVideoFiles::extract_audio;
    config.auto_arm = false;
    config.save_clip_hotkey = "alt+f1";
    config.save_sound = sentiment::core::SaveSound::shutter;

    const std::string text = config_to_text(config);
    EXPECT_EQ(config_to_text(parse_config(text, defaults())), text);
    EXPECT_EQ(parse_config(text, defaults()).libobs.clip_directory, config.libobs.clip_directory);
    EXPECT_EQ(parse_config(text, defaults()).libobs.encoder.disabled_vendors, config.libobs.encoder.disabled_vendors);
    EXPECT_EQ(config_to_text(parse_config(config_to_text(defaults()), defaults())), config_to_text(defaults()));
}

// guards against: a sound played or saved under another one's name, as the names are matched to the
// enum by their order
// expected: every name reads as its own sound and is written back as the same name
// how: read each name and look for it in the text written from it
TEST(EngineConfigTest, EverySaveSoundHasItsOwnName)
{
    using sentiment::core::SaveSound;
    const std::vector<std::pair<std::string, SaveSound>> sounds{{"off", SaveSound::off},
                                                                {"chime", SaveSound::chime},
                                                                {"pop", SaveSound::pop},
                                                                {"bell", SaveSound::bell},
                                                                {"shutter", SaveSound::shutter}};
    for (const auto& [name, sound] : sounds) {
        const EngineConfig config = parse_config(R"({"save_sound": ")" + name + R"("})", defaults());
        EXPECT_EQ(config.save_sound, sound) << name;
        EXPECT_NE(config_to_text(config).find('"' + name + '"'), std::string::npos) << name;
    }
}

TEST(EngineConfigTest, ListsAVendorOnceHoweverOftenItIsNamed)
{
    const EngineConfig config =
        parse_config(R"({"disabled_encoder_vendors": ["amd", "amd", "nvidia"]})", defaults());
    EXPECT_EQ(config.libobs.encoder.disabled_vendors, (std::vector{EncoderVendor::amd, EncoderVendor::nvidia}));
}

// guards against: a bad config being half used, so the engine runs with settings the user didn't mean
// expected: each of these is refused with a message that names the key and what is wrong
// how: parse a file with one bad key at a time
TEST(EngineConfigTest, RefusesAnythingItCantUseAndNamesTheKey)
{
    EXPECT_NE(parse_error("not json at all")->find("not valid json"), std::string::npos);
    EXPECT_NE(parse_error("[1, 2]")->find("one json object"), std::string::npos);
    EXPECT_NE(parse_error("")->find("not valid json"), std::string::npos);

    const struct {
        const char* text;
        const char* key;
    } bad[] = {
        {R"({"clip_directory": "Clips"})", "clip_directory"},
        {R"({"clip_directory": ""})", "clip_directory"},
        {R"({"clip_directory": 5})", "clip_directory"},
        {R"({"recordings_directory": "relative\\path"})", "recordings_directory"},
        {R"({"buffer_length_seconds": 0})", "buffer_length_seconds"},
        {R"({"buffer_length_seconds": 601})", "buffer_length_seconds"},
        {R"({"buffer_length_seconds": 30.5})", "buffer_length_seconds"},
        {R"({"buffer_length_seconds": "30"})", "buffer_length_seconds"},
        {R"({"video_bitrate_kbps": 0})", "video_bitrate_kbps"},
        {R"({"audio_bitrate_kbps": 1000000})", "audio_bitrate_kbps"},
        {R"({"output_width": 1921})", "output_width"},
        {R"({"output_width": 4098})", "output_width"},
        {R"({"output_width": 64})", "output_width"},
        {R"({"output_height": 2306})", "output_height"},
        {R"({"output_height": 1080.5})", "output_height"},
        {R"({"output_size_follows_monitor": 1})", "output_size_follows_monitor"},
        {R"({"fps": 0})", "fps"},
        {R"({"fps": 241})", "fps"},
        {R"({"fps": "60"})", "fps"},
        {R"({"monitor_index": -1})", "monitor_index"},
        {R"({"monitor_index": 64})", "monitor_index"},
        {R"({"microphone_device_id": true})", "microphone_device_id"},
        {R"({"missing_video": "ignore"})", "missing_video"},
        {R"({"black_video_files": "delete"})", "black_video_files"},
        {R"({"disabled_encoder_vendors": "nvidia"})", "disabled_encoder_vendors"},
        {R"({"disabled_encoder_vendors": ["apple"]})", "disabled_encoder_vendors"},
        {R"({"auto_arm": "yes"})", "auto_arm"},
        {R"({"separate_audio_tracks": 2})", "separate_audio_tracks"},
        {R"({"app_audio_tracks": "Discord.exe"})", "app_audio_tracks"},
        {R"({"app_audio_tracks": [1]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": [""]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": [".exe"]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": ["Discord"]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": ["C:\\Discord.exe"]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": ["bin/Discord.exe"]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": ["*.exe"]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": ["a.exe", "A.EXE"]})", "app_audio_tracks"},
        {R"({"app_audio_tracks": ["a.exe", "b.exe", "c.exe", "d.exe"]})", "app_audio_tracks"},
        {R"({"save_sound": "loud"})", "save_sound"},
        {R"({"microphone_noise_reduction": 1})", "microphone_noise_reduction"},
        {R"({"save_clip_hotkey": ""})", "save_clip_hotkey"},
        {R"({"save_clip_hotkey": 7})", "save_clip_hotkey"},
        {R"({"save_clip_hotkey": "f10"})", "save_clip_hotkey"},
        {R"({"save_clip_hotkey": "ctrl+banana"})", "save_clip_hotkey"},
    };
    for (const auto& [text, key] : bad) {
        const auto message = parse_error(text);
        ASSERT_TRUE(message) << text;
        EXPECT_NE(message->find(key), std::string::npos) << text << " -> " << *message;
    }
}

// guards against: settings from a newer version, or a typo, keeping the engine from starting, being
// ignored without a trace, or being lost from the file
// expected: the settings it knows are used, the others are named, and all stay in the file, also
// after a monitor is saved into it
// how: load a file with unknown keys of several types around a known one, then save a monitor
TEST(EngineConfigTest, IgnoresKeysItDoesntKnowButNamesAndKeepsThem)
{
    TempDirectory directory;
    const auto path = directory.path() / "engine-config.json";
    const std::string text = R"({"from_the_future": ["a", "b"], "buffer_length_seconds": 12, "buffer_lenght_seconds": 30})";
    std::ofstream{path, std::ios::binary} << text;

    const std::vector<std::string> unknown{"from_the_future", "buffer_lenght_seconds"};
    const EngineConfig config = load_or_create_config(path, defaults());
    EXPECT_EQ(config.libobs.buffer_length, 12s);
    EXPECT_EQ(config.unknown_keys, unknown);
    EXPECT_EQ(read_text(path), text);

    sentiment::config::save_monitor_id(path, "monitor");
    const EngineConfig saved = load_or_create_config(path, defaults());
    EXPECT_EQ(saved.libobs.capture.monitor_id, "monitor");
    EXPECT_EQ(saved.unknown_keys, unknown);
    EXPECT_NE(read_text(path).find(R"(["a","b"])"), std::string::npos);
    EXPECT_TRUE(defaults().unknown_keys.empty());
}

// guards against: a missing config stopping the engine on its first run, or an existing config
// being overwritten
// expected: no file creates one (and its folder) with the defaults and returns them; an existing
// file is read and left byte for byte as it was
// how: load from a folder that doesn't exist yet, edit the created file, load again
TEST(EngineConfigTest, CreatesTheFileOnFirstRunAndNeverOverwritesIt)
{
    TempDirectory directory;
    const auto path = directory.path() / "Sentiment" / "engine-config.json";

    const EngineConfig first = load_or_create_config(path, defaults());
    EXPECT_EQ(config_to_text(first), config_to_text(defaults()));
    ASSERT_TRUE(std::filesystem::exists(path));
    EXPECT_FALSE(std::filesystem::exists(path.string() + ".tmp"));

    const std::string edited = "{\n  \"buffer_length_seconds\": 12\n}\n";
    std::ofstream{path, std::ios::binary} << edited;
    const EngineConfig second = load_or_create_config(path, defaults());
    EXPECT_EQ(second.libobs.buffer_length, 12s);
    EXPECT_EQ(read_text(path), edited);
}

// guards against: an error that doesn't say which file to fix
// expected: the message names the file and the key
// how: load a file with a bad value
TEST(EngineConfigTest, NamesTheFileWhenItsContentIsRefused)
{
    TempDirectory directory;
    const auto path = directory.path() / "engine-config.json";
    std::ofstream{path, std::ios::binary} << R"({"auto_arm": 3})";

    try {
        load_or_create_config(path, defaults());
        FAIL() << "expected a ConfigError";
    } catch (const ConfigError& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find("engine-config.json"), std::string::npos) << message;
        EXPECT_NE(message.find("auto_arm"), std::string::npos) << message;
    }
}

TEST(EngineConfigTest, TheDefaultPathIsInTheSentimentFolderOfTheLocalAppData)
{
    const auto path = sentiment::config::default_config_path();
    EXPECT_EQ(path.parent_path(), sentiment::platform::local_app_data_dir() / "Sentiment");
    EXPECT_EQ(path.extension(), ".json");
}

} // namespace

// guards against: choosing a monitor undoing what the user changed in the file since the engine
// started, or replacing a file they are half way through editing
// expected: only the monitor's key changes; a file that can't be used is left byte for byte
// how: save into an edited file, then into a broken one
TEST(EngineConfigTest, SavesTheChosenMonitorWithoutLosingOtherEdits)
{
    TempDirectory directory;
    const auto path = directory.path() / "engine-config.json";
    std::ofstream{path, std::ios::binary} << R"({"buffer_length_seconds": 12, "monitor_index": 1})";

    sentiment::config::save_monitor_id(path, R"(\?\DISPLAY#XYZ)");
    const EngineConfig saved = load_or_create_config(path, defaults());
    EXPECT_EQ(saved.libobs.capture.monitor_id, R"(\?\DISPLAY#XYZ)");
    EXPECT_EQ(saved.libobs.capture.monitor_index, 1u);
    EXPECT_EQ(saved.libobs.buffer_length, 12s);
    EXPECT_EQ(read_text(path).find("clip_directory"), std::string::npos);

    const std::string broken = "{\"buffer_length_seconds\": 12,";
    std::ofstream{path, std::ios::binary} << broken;
    EXPECT_THROW(sentiment::config::save_monitor_id(path, "other"), ConfigError);
    EXPECT_EQ(read_text(path), broken);
}

// guards against: a changed setting that is never applied because the comparison doesn't know it
// expected: no key for equal configs, the changed ones otherwise, and every key of the file is found
// how: change each value of the json text in turn and compare with the defaults
TEST(EngineConfigTest, NamesTheKeysThatDiffer)
{
    using sentiment::config::changed_keys;
    EXPECT_TRUE(changed_keys(defaults(), defaults()).empty());
    const EngineConfig two = parse_config(R"({"fps": 30, "save_sound": "pop"})", defaults());
    EXPECT_EQ(changed_keys(defaults(), two), (std::vector<std::string>{"fps", "save_sound"}));

    const std::vector<std::pair<std::string, std::string>> other = {
        {"clip_directory", R"("C:\\Other")"}, {"recordings_directory", R"("C:\\Other")"},
        {"buffer_length_seconds", "12"},      {"video_bitrate_kbps", "1000"},
        {"audio_bitrate_kbps", "96"},         {"separate_audio_tracks", "false"},
        {"app_audio_tracks", R"(["a.exe"])"},
        {"output_width", "1280"},             {"output_height", "720"},
        {"output_size_follows_monitor", "true"},
        {"fps", "30"},                        {"monitor_index", "1"},
        {"monitor_id", R"("m")"},             {"desktop_audio_device_id", R"("d")"},
        {"microphone_device_id", R"("d")"},   {"microphone_noise_reduction", "true"},
        {"missing_video", R"("black_video")"}, {"black_video_files", R"("extract_audio")"},
        {"disabled_encoder_vendors", R"(["amd"])"}, {"auto_arm", "false"},
        {"save_clip_hotkey", R"("ctrl+f9")"}, {"save_sound", R"("bell")"},
    };
    for (const auto& [key, value] : other) {
        const EngineConfig changed = parse_config("{\"" + key + "\": " + value + "}", defaults());
        EXPECT_EQ(changed_keys(defaults(), changed), std::vector<std::string>{key});
    }
    const std::string text = config_to_text(defaults());
    EXPECT_EQ(static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')), other.size() + 2);
}

TEST(EngineConfigFileTest, SavesTheAudioDeviceUnderItsKindsKey)
{
    const sentiment::test::TempDirectory temp;
    const auto path = temp.path() / "engine-config.json";
    std::ofstream{path, std::ios::binary} << R"({"buffer_length_seconds": 12})";
    sentiment::config::save_audio_device_id(path, sentiment::core::AudioKind::desktop, "speakers");
    sentiment::config::save_audio_device_id(path, sentiment::core::AudioKind::microphone, "");
    const auto saved = sentiment::config::load_or_create_config(path, sentiment::config::EngineConfig{});
    EXPECT_EQ(saved.libobs.capture.desktop_audio_device_id, "speakers");
    EXPECT_EQ(saved.libobs.capture.microphone_device_id, "");
    EXPECT_EQ(saved.libobs.buffer_length, std::chrono::seconds{12});
}

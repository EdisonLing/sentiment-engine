// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/save_sound.hpp"
#include "obs/libobs_output.hpp"
#include "obs/obs_context.hpp"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::config {

// everything the user can set about the engine, read from the config file at startup and again when
// a client asks for it
struct EngineConfig {
    // the size and rate of the recorded picture; every monitor is scaled to fit it, keeping its
    // aspect ratio
    obs::VideoSettings video;
    // record at the size of the captured monitor instead, as far as encoders can (see
    // core::fit_picture_size); the size above is then only used while there is no monitor
    bool output_size_follows_monitor = false;
    // what libobs captures and encodes, and where replay clips go and how long the buffer is
    obs::LibobsSettings libobs;
    // where recordings are written; created when the first one starts
    std::filesystem::path recordings_directory;
    // arm the replay buffer as soon as the engine starts
    bool auto_arm = true;
    // the key combination that saves a clip, e.g. "ctrl+alt+f10" (the syntax of
    // platform::parse_hotkey, which the config checks)
    std::string save_clip_hotkey = "ctrl+alt+f10";
    // the sound played when a clip was saved
    core::SaveSound save_sound = core::SaveSound::off;
    // the keys of the file this version doesn't know. they change nothing, but are kept to be reported
    std::vector<std::string> unknown_keys;
};

// a config file the engine can't use; what() names the file's key and what is wrong with it
class ConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// the settings used for every key a config file leaves out. clips and recordings go in folders
// under the user's videos folder
EngineConfig default_config(const std::filesystem::path& videos_directory);

// where this build's engine keeps its config file: %LOCALAPPDATA%\Sentiment\engine-config-dev.json
// for dev builds, engine-config.json otherwise
std::filesystem::path default_config_path();

// reads a config from json text: keys that are present replace the defaults, keys that are left
// out keep them. a key it doesn't know, from another version or a typo, only goes in unknown_keys.
// throws ConfigError for text that isn't a json object, a value of the wrong type or out of range,
// or a folder that isn't an absolute path (the engine changes its working directory, so a relative
// one would point somewhere else)
EngineConfig parse_config(std::string_view text, const EngineConfig& defaults);

// the config as readable json text with every key, which parse_config reads back to the same
// config
std::string config_to_text(const EngineConfig& config);

// the keys of the settings that differ, in the order of the file
std::vector<std::string> changed_keys(const EngineConfig& before, const EngineConfig& after);

// reads the config file. if there is none, writes the defaults to it (creating its folder) so the
// user has a file to edit, and returns them. throws ConfigError for a file parse_config rejects,
// with the file's path in the message, and std::filesystem::filesystem_error if the file can't be
// read or written
EngineConfig load_or_create_config(const std::filesystem::path& path, const EngineConfig& defaults);

// writes the chosen monitor into the config file and leaves everything else as the file has it, so
// edits made since the engine started are kept. throws ConfigError if the file can't be used as it
// is (it is then left alone), and std::filesystem::filesystem_error if it can't be read or written
void save_monitor_id(const std::filesystem::path& path, const std::string& monitor_id);

// writes the chosen audio device of one kind into the config file, like save_monitor_id
void save_audio_device_id(const std::filesystem::path& path, core::AudioKind kind, const std::string& device_id);

} // namespace sentiment::config

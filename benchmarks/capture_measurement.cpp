// SPDX-License-Identifier: GPL-2.0-or-later

#include "capture_measurement.hpp"

#include "config/engine_config.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <system_error>

namespace json = boost::json;

namespace sentiment::benchmark {

namespace {

// the whole text as a number, or nothing
std::optional<std::uint32_t> read_number(std::string_view text)
{
    std::uint32_t number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional{number} : std::nullopt;
}

// throws what the engine's settings say about this key, if they refuse it
void check_setting(const char* key, std::uint32_t value)
{
    try {
        config::parse_config("{\"" + std::string{key} + "\": " + std::to_string(value) + "}", config::EngineConfig{});
    } catch (const config::ConfigError& error) {
        throw OptionsError{error.what()};
    }
}

// a picture from text such as 3840x2160@120
Picture read_picture(std::string_view text)
{
    const std::size_t by = text.find('x');
    const std::size_t at = text.find('@');
    if (by != std::string_view::npos && at != std::string_view::npos && by < at) {
        const auto width = read_number(text.substr(0, by));
        const auto height = read_number(text.substr(by + 1, at - by - 1));
        const auto fps = read_number(text.substr(at + 1));
        if (width && height && fps) {
            check_setting("output_width", *width);
            check_setting("output_height", *height);
            check_setting("fps", *fps);
            return {*width, *height, *fps};
        }
    }
    throw OptionsError{"\"" + std::string{text} + "\" isn't a picture such as 3840x2160@120"};
}

// the pictures from a list with commas
std::vector<Picture> read_pictures(std::string_view text)
{
    std::vector<Picture> pictures;
    for (;;) {
        const std::size_t comma = text.find(',');
        pictures.push_back(read_picture(text.substr(0, comma)));
        if (comma == std::string_view::npos) {
            return pictures;
        }
        text.remove_prefix(comma + 1);
    }
}

// a number with one digit after the point
std::string one_digit(double value)
{
    const auto tenths = static_cast<long long>(std::llround(value * 10));
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
}

// how many of the frames, as "3 of 1800 (0.2%)", or "none"
std::string share(std::uint32_t part, std::uint32_t whole)
{
    if (part == 0) {
        return "none";
    }
    return std::to_string(part) + " of " + std::to_string(whole) + " (" +
           one_digit(whole == 0 ? 0 : 100.0 * part / whole) + "%)";
}

// the time in the middle; of two in the middle the longer one
std::chrono::milliseconds median(std::vector<std::chrono::milliseconds> times)
{
    std::sort(times.begin(), times.end());
    return times[times.size() / 2];
}

// how long the saves took, and how many failed
std::string describe_saves(const Measurement& measurement)
{
    std::string text;
    if (!measurement.saves.empty()) {
        text = std::to_string(median(measurement.saves).count()) + " ms";
    }
    if (measurement.failed_saves > 0) {
        text += (text.empty() ? "" : ", ") + std::to_string(measurement.failed_saves) + " failed";
    }
    return text.empty() ? "not tried" : text;
}

// bytes in the MB Windows shows
std::string megabytes(std::uint64_t bytes)
{
    constexpr std::uint64_t kMegabyte = 1u << 20;
    return std::to_string((bytes + kMegabyte / 2) / kMegabyte) + " MB";
}

} // namespace

// an argument that is unknown is refused, as a typo would otherwise measure something else for minutes
Options parse_options(const std::vector<std::string>& arguments)
{
    Options options;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& name = arguments[i];
        const auto value = [&]() -> const std::string& {
            if (i + 1 == arguments.size()) {
                throw OptionsError{name + " needs a value"};
            }
            return arguments[++i];
        };
        if (name == "--pictures") {
            options.pictures = read_pictures(value());
        } else if (name == "--buffer-seconds") {
            const auto seconds = read_number(value());
            if (!seconds) {
                throw OptionsError{"--buffer-seconds must be a whole number"};
            }
            check_setting("buffer_length_seconds", *seconds);
            options.buffer = std::chrono::seconds{*seconds};
        } else if (name == "--screen-as-is") {
            options.moving_picture = false;
        } else if (name == "--help") {
            options.help = true;
        } else {
            throw OptionsError{"unknown option " + name};
        }
    }
    return options;
}

// kept next to the options it lists
std::string usage()
{
    return "measures what recording the main monitor costs, one picture size and rate after another:\n"
           "frames that were dropped, how busy the encoder, processor and memory are, and how long a\n"
           "clip takes to save. it takes about a minute for each, makes no sound, uses none of your\n"
           "settings and deletes the clips it makes. it needs an unlocked PC and no running engine\n"
           "\n"
           "sentiment-capture-benchmark [options]\n"
           "  --pictures 1920x1080@60,3840x2160@120   the sizes and rates to measure\n"
           "  --buffer-seconds 30                     the length of the replay buffer, and of the clips\n"
           "  --screen-as-is                          record what is on the screen (a game, say) instead\n"
           "                                          of covering it with slowly moving stripes\n"
           "\n"
           "hold Esc, or press Ctrl+C, to stop\n";
}

// the form read_picture reads
std::string to_text(const Picture& picture)
{
    return std::to_string(picture.width) + "x" + std::to_string(picture.height) + "@" + std::to_string(picture.fps);
}

// 4K has four times the pixels of 1080p, and gets 32000
std::uint32_t bitrate_for(const Picture& picture)
{
    constexpr std::uint64_t kPixelsOf1080p = std::uint64_t{1920} * 1080;
    const std::uint64_t default_bitrate = obs::EncoderSettings{}.video_bitrate_kbps;
    const std::uint64_t pixels = std::uint64_t{picture.width} * picture.height;
    return static_cast<std::uint32_t>(std::max<std::uint64_t>(default_bitrate * pixels / kPixelsOf1080p, 1));
}

// every field under its own name
std::string to_json(const Measurement& measurement)
{
    json::array saves;
    for (const std::chrono::milliseconds save : measurement.saves) {
        saves.emplace_back(save.count());
    }
    json::object object;
    object["width"] = measurement.picture.width;
    object["height"] = measurement.picture.height;
    object["fps"] = measurement.picture.fps;
    object["failure"] = measurement.failure;
    object["encoder"] = measurement.encoder;
    object["drawn"] = measurement.drawn;
    object["late"] = measurement.late;
    object["encoded"] = measurement.encoded;
    object["skipped"] = measurement.skipped;
    object["encoder_load"] = measurement.encoder_load ? json::value{*measurement.encoder_load} : json::value{nullptr};
    object["processor"] = measurement.processor;
    object["memory_bytes"] = measurement.memory_bytes;
    object["saves_ms"] = std::move(saves);
    object["failed_saves"] = measurement.failed_saves;
    object["clip_bytes"] = measurement.clip_bytes;
    return json::serialize(object);
}

// a field that is missing throws
Measurement measurement_from_json(std::string_view text)
{
    const json::value root = json::parse(text);
    const json::object& object = root.as_object();
    const auto number = [&object](const char* key) { return object.at(key).to_number<std::uint32_t>(); };
    Measurement measurement;
    measurement.picture = {number("width"), number("height"), number("fps")};
    measurement.failure = json::value_to<std::string>(object.at("failure"));
    measurement.encoder = json::value_to<std::string>(object.at("encoder"));
    measurement.drawn = number("drawn");
    measurement.late = number("late");
    measurement.encoded = number("encoded");
    measurement.skipped = number("skipped");
    if (!object.at("encoder_load").is_null()) {
        measurement.encoder_load = object.at("encoder_load").to_number<double>();
    }
    measurement.processor = object.at("processor").to_number<double>();
    measurement.memory_bytes = object.at("memory_bytes").to_number<std::uint64_t>();
    for (const json::value& save : object.at("saves_ms").as_array()) {
        measurement.saves.emplace_back(save.to_number<std::int64_t>());
    }
    measurement.failed_saves = object.at("failed_saves").to_number<int>();
    measurement.clip_bytes = object.at("clip_bytes").to_number<std::uint64_t>();
    return measurement;
}

// one line for each picture. a clip save is the median of the saves
std::string to_table(const std::vector<Measurement>& measurements)
{
    std::string table = "| picture | encoder | frames drawn too late | frames the encoder skipped | encoder load | CPU (of one core) | "
                        "memory | saving a clip | clip size |\n|---|---|---|---|---|---|---|---|---|\n";
    for (const Measurement& measurement : measurements) {
        table += "| " + to_text(measurement.picture) + " | ";
        if (!measurement.failure.empty()) {
            table += "failed: " + measurement.failure + " | | | | | | | |\n";
            continue;
        }
        table += measurement.encoder + " | " + share(measurement.late, measurement.drawn) + " | " + share(measurement.skipped, measurement.encoded) +
                 " | " + (measurement.encoder_load ? one_digit(*measurement.encoder_load) + "%" : "unknown") + " | " +
                 one_digit(measurement.processor) + "% | " + megabytes(measurement.memory_bytes) + " | " +
                 describe_saves(measurement) + " | " + megabytes(measurement.clip_bytes) + " |\n";
    }
    return table;
}

// the names look like pid_1234_luid_0x00000000_0x0000D1A5_phys_0_eng_5_engtype_VideoEncode, where AMD's
// driver says "Video Codec 0"
bool counts_encoding_of(std::string_view counter, std::uint32_t process_id)
{
    if (!counter.starts_with("pid_" + std::to_string(process_id) + "_")) {
        return false;
    }
    constexpr std::string_view kType = "engtype_";
    const std::size_t type = counter.find(kType);
    if (type == std::string_view::npos) {
        return false;
    }
    const std::string_view engine = counter.substr(type + kType.size());
    return engine.find("Encode") != std::string_view::npos || engine.find("Codec") != std::string_view::npos;
}

} // namespace sentiment::benchmark

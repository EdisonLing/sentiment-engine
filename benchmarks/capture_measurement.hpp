// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sentiment::benchmark {

// a picture to record while measuring
struct Picture {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t fps = 0;

    bool operator==(const Picture&) const = default;
};

// what to measure
struct Options {
    // measured one after another; 1080p as a baseline, then 4K up to the highest rate the engine takes
    std::vector<Picture> pictures{{1920, 1080, 60},  {1920, 1080, 240}, {2560, 1440, 120}, {3840, 2160, 60},
                                  {3840, 2160, 120}, {3840, 2160, 160}, {3840, 2160, 240}};
    // the length of the replay buffer, which is filled before a clip is saved
    std::chrono::seconds buffer{30};
    // cover the captured monitor with moving stripes, so every run captures the same thing; false
    // captures whatever is on the screen, such as a game
    bool moving_picture = true;
    // only print how the command is used
    bool help = false;
};

// a command line that makes no sense; what() says why
class OptionsError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// reads the command line, without the program's name. throws OptionsError, also for a picture or
// length the engine's settings don't take
Options parse_options(const std::vector<std::string>& arguments);

// how the command is used
std::string usage();

// a picture as it is written on the command line, e.g. 3840x2160@120
std::string to_text(const Picture& picture);

// a video bitrate that suits the picture's size: the engine's default at 1080p, and more in
// proportion. the rate doesn't count, as it doesn't in the settings
std::uint32_t bitrate_for(const Picture& picture);

// what was measured with one picture
struct Measurement {
    Picture picture;
    // why there are no numbers; empty if there are
    std::string failure;
    // libobs's name of the encoder that was used
    std::string encoder;
    // the frames libobs drew, and those it was too late for
    std::uint32_t drawn = 0;
    std::uint32_t late = 0;
    // the frames the encoder was given, and those it was too slow for
    std::uint32_t encoded = 0;
    std::uint32_t skipped = 0;
    // how busy the graphics card's encoder was with this, in percent; empty if Windows doesn't say
    std::optional<double> encoder_load;
    // processor time in percent of one core
    double processor = 0;
    // memory of the process with a full buffer
    std::uint64_t memory_bytes = 0;
    // from asking for a clip until it was written, for each clip that was
    std::vector<std::chrono::milliseconds> saves;
    int failed_saves = 0;
    // the size of the last clip
    std::uint64_t clip_bytes = 0;

    bool operator==(const Measurement&) const = default;
};

// a measurement as json, to hand it from the process that measured to the one that prints
std::string to_json(const Measurement& measurement);

// reads it back; throws std::exception for anything else
Measurement measurement_from_json(std::string_view text);

// the measurements as a table for docs/development/performance.md
std::string to_table(const std::vector<Measurement>& measurements);

// whether a "GPU Engine" counter of Windows with this name counts the video encoder's work for the
// process. some drivers have one engine for encoding, others one for encoding and decoding
bool counts_encoding_of(std::string_view counter, std::uint32_t process_id);

} // namespace sentiment::benchmark

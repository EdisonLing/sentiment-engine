// SPDX-License-Identifier: GPL-2.0-or-later

#include "capture_measurement.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <exception>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using namespace sentiment::benchmark;

namespace {

// a measurement with every field filled in
Measurement full_measurement()
{
    return {.picture = {3840, 2160, 120},
            .failure = "",
            .encoder = "h264_texture_amf",
            .drawn = 4200,
            .late = 3,
            .encoded = 4197,
            .skipped = 42,
            .encoder_load = 87.25,
            .processor = 14.04,
            .memory_bytes = 512ull * 1024 * 1024,
            .saves = {300ms, 100ms, 200ms},
            .failed_saves = 0,
            .clip_bytes = 120ull * 1024 * 1024};
}

} // namespace

TEST(BenchmarkOptions, MeasuresUpTo4KAt240WithoutArguments)
{
    const Options options = parse_options({});
    EXPECT_EQ(options.pictures.front(), (Picture{1920, 1080, 60}));
    EXPECT_EQ(options.pictures.back(), (Picture{3840, 2160, 240}));
    EXPECT_EQ(options.buffer, 30s);
    EXPECT_TRUE(options.moving_picture);
}

TEST(BenchmarkOptions, ReadsEveryOption)
{
    const Options options = parse_options(
        {"--pictures", "1280x720@30,3840x2160@120", "--buffer-seconds", "60", "--screen-as-is", "--help"});
    EXPECT_EQ(options.pictures, (std::vector<Picture>{{1280, 720, 30}, {3840, 2160, 120}}));
    EXPECT_EQ(options.buffer, 60s);
    EXPECT_FALSE(options.moving_picture);
    EXPECT_TRUE(options.help);
}

// guards against: a typo measuring something else for minutes, or a picture no engine would record
// expected: every one of these is refused
// how: read each
TEST(BenchmarkOptions, RefusesWhatMakesNoSense)
{
    const std::vector<std::vector<std::string>> wrong{
        {"--picture", "1920x1080@60"},
        {"--pictures"},
        {"--pictures", ""},
        {"--pictures", "1920x1080"},
        {"--pictures", "1920x1080@60,"},
        {"--pictures", "1920@60x1080"},
        {"--pictures", "-1920x1080@60"},
        {"--pictures", "1920x1080@60fps"},
        {"--pictures", "1920x1080@0"},
        {"--pictures", "1920x1080@100000"},
        {"--pictures", "100000x1080@60"},
        {"--buffer-seconds", "0"},
        {"--buffer-seconds", "soon"},
    };
    for (const auto& arguments : wrong) {
        EXPECT_THROW(parse_options(arguments), OptionsError) << arguments.back();
    }
}

// the picture is handed to the measuring process in this form
TEST(BenchmarkOptions, ReadsAPictureItWrote)
{
    for (const Picture& picture : Options{}.pictures) {
        EXPECT_EQ(parse_options({"--pictures", to_text(picture)}).pictures, std::vector{picture});
    }
}

TEST(CaptureMeasurement, BitrateGrowsWithTheSizeOnly)
{
    EXPECT_EQ(bitrate_for({1920, 1080, 60}), 8000u);
    EXPECT_EQ(bitrate_for({3840, 2160, 60}), 32000u);
    EXPECT_EQ(bitrate_for({3840, 2160, 240}), 32000u);
}

// guards against: a number lost or swapped between the process that measured and the one that prints
// expected: everything comes back as it was, with and without a load, a failure and saves
// how: write and read measurements whose fields all differ
TEST(CaptureMeasurement, ComesBackFromJsonAsItWas)
{
    Measurement measurement = full_measurement();
    EXPECT_EQ(measurement_from_json(to_json(measurement)), measurement);
    measurement.encoder_load.reset();
    measurement.saves.clear();
    measurement.failed_saves = 3;
    measurement.failure = "no \"monitor\"";
    EXPECT_EQ(measurement_from_json(to_json(measurement)), measurement);
}

TEST(CaptureMeasurement, RefusesTextThatIsNoMeasurement)
{
    EXPECT_THROW(measurement_from_json(""), std::exception);
    EXPECT_THROW(measurement_from_json("{}"), std::exception);
}

// the whole line, as it goes into the documentation
TEST(CaptureMeasurement, WritesATableLineForEachPicture)
{
    Measurement perfect = full_measurement();
    perfect.late = 0;
    perfect.skipped = 0;
    perfect.encoder_load.reset();
    perfect.saves.clear();
    perfect.failed_saves = 3;
    Measurement failed;
    failed.picture = {3840, 2160, 240};
    failed.failure = "no encoder";
    const std::string table = to_table({full_measurement(), perfect, failed});
    EXPECT_NE(table.find("| 3840x2160@120 | h264_texture_amf | 3 of 4200 (0.1%) | 42 of 4197 (1.0%) | 87.3% | 14.0% | 512 MB | 200 ms | 120 MB |\n"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("| 3840x2160@120 | h264_texture_amf | none | none | unknown | 14.0% | 512 MB | 3 failed | 120 MB |\n"), std::string::npos)
        << table;
    EXPECT_NE(table.find("| 3840x2160@240 | failed: no encoder | | | | | | | |\n"), std::string::npos) << table;
}

// guards against: counting another program's encoding, or this one's drawing, as this one's encoding
// expected: only the encoder's counters of this process count, by either name drivers give it
// how: names as Windows writes them; process 123 is not process 12
TEST(CaptureMeasurement, KnowsTheEncoderCountersOfAProcess)
{
    const std::string rest = "_luid_0x00000000_0x0000D1A5_phys_0_eng_5_engtype_";
    EXPECT_TRUE(counts_encoding_of("pid_12" + rest + "VideoEncode", 12));
    EXPECT_TRUE(counts_encoding_of("pid_12" + rest + "Video Codec 0", 12));
    EXPECT_FALSE(counts_encoding_of("pid_123" + rest + "VideoEncode", 12));
    EXPECT_FALSE(counts_encoding_of("pid_12" + rest + "3D", 12));
    EXPECT_FALSE(counts_encoding_of("pid_12" + rest + "VideoDecode", 12));
    EXPECT_FALSE(counts_encoding_of("", 12));
}

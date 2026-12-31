// SPDX-License-Identifier: GPL-2.0-or-later

#include "log_capture.hpp"
#include "obs/audio_mixes.hpp"
#include "obs/capture_sources.hpp"
#include "obs/desktop_sound_source.hpp"
#include "obs/divided_sound.hpp"
#include "obs/encoder_set.hpp"
#include "obs/obs_context.hpp"
#include "obs/process_sound_capture.hpp"
#include "platform/monitors.hpp"
#include "platform/process.hpp"
#include "platform/processes.hpp"
#include "platform/sound_player.hpp"
#include "test_tone.hpp"

#include <gtest/gtest.h>
#include <obs.h>
#include <util/bmem.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using sentiment::obs::CaptureSettings;
using sentiment::obs::CaptureSources;
using sentiment::obs::EncoderSet;
using sentiment::obs::EncoderSettings;
using sentiment::obs::EncoderVendor;
using sentiment::obs::MissingVideo;
using sentiment::obs::ObsContext;
using sentiment::obs::VideoSettings;
using sentiment::test::LogCapture;

namespace {

// a monitor index no machine has, so the monitor is missing wherever the test runs
constexpr std::size_t kMissingMonitor = 99;

// whether a libobs output channel has a source on it
bool channel_has_source(std::uint32_t channel)
{
    obs_source_t* source = obs_get_output_source(channel);
    const bool present = source != nullptr;
    obs_source_release(source);
    return present;
}

// the libobs mixes the source on the channel feeds, one bit each; 0 without a source
std::uint32_t mixes_of_channel(std::uint32_t channel)
{
    obs_source_t* source = obs_get_output_source(channel);
    const std::uint32_t mixes = source != nullptr ? obs_source_get_audio_mixers(source) : 0;
    obs_source_release(source);
    return mixes;
}

// the ids of the filters on the source of the channel
std::vector<std::string> filters_of_channel(std::uint32_t channel)
{
    std::vector<std::string> ids;
    obs_source_t* source = obs_get_output_source(channel);
    if (source != nullptr) {
        obs_source_enum_filters(
            source,
            [](obs_source_t*, obs_source_t* filter, void* result) {
                static_cast<std::vector<std::string>*>(result)->emplace_back(obs_source_get_id(filter));
            },
            &ids);
    }
    obs_source_release(source);
    return ids;
}

// how loud the test tone is in what the source on the channel captures for a moment
double tone_heard_on_channel(std::uint32_t channel)
{
    struct Captured {
        std::mutex mutex;
        std::vector<float> samples;
    } captured;
    const auto collect = [](void* data, obs_source_t*, const audio_data* audio, bool) {
        auto& into = *static_cast<Captured*>(data);
        const auto* samples = reinterpret_cast<const float*>(audio->data[0]);
        const std::lock_guard lock{into.mutex};
        into.samples.insert(into.samples.end(), samples, samples + audio->frames);
    };
    obs_source_t* source = obs_get_output_source(channel);
    obs_source_add_audio_capture_callback(source, collect, &captured);
    Sleep(800);
    obs_source_remove_audio_capture_callback(source, collect, &captured);
    obs_source_release(source);
    return sentiment::test::test_tone_level(captured.samples);
}

// the same while this process plays it
double tone_captured_on_channel(std::uint32_t channel)
{
    // a capture takes a moment to open
    Sleep(500);
    sentiment::platform::SoundPlayer player{sentiment::test::make_test_tone(1500ms)};
    player.play();
    Sleep(400);
    return tone_heard_on_channel(channel);
}

// notes when a source has the test tone, from its construction to its end
class ToneWatch {
public:
    // keeps the source
    explicit ToneWatch(obs_source_t* source)
        : source_{source}
    {
        obs_source_add_audio_capture_callback(source_, &ToneWatch::hear, this);
    }

    ~ToneWatch()
    {
        obs_source_remove_audio_capture_callback(source_, &ToneWatch::hear, this);
        obs_source_release(source_);
    }

    ToneWatch(const ToneWatch&) = delete;
    ToneWatch& operator=(const ToneWatch&) = delete;

    // when the first and the last piece with the tone was captured, on the clock of libobs; empty if
    // there was none
    std::optional<std::chrono::nanoseconds> first() const { return read(first_); }
    std::optional<std::chrono::nanoseconds> last() const { return read(last_); }

    // the longest time without the tone between its first and its last piece, and when it began
    struct Break {
        std::chrono::nanoseconds length{};
        std::chrono::nanoseconds at{};
    };

    Break longest_break() const
    {
        const std::lock_guard lock{mutex_};
        return longest_break_;
    }

    // waits for the tone; false if it doesn't come in time
    bool wait(std::chrono::milliseconds most) const
    {
        const auto give_up = std::chrono::steady_clock::now() + most;
        while (!first() && std::chrono::steady_clock::now() < give_up) {
            Sleep(10);
        }
        return first().has_value();
    }

private:
    // 20 ms, enough to tell the tone from silence, and how many of them have to have it in a row: music
    // is that loud up there for a moment only
    static constexpr std::size_t kPiece = sentiment::test::kTestToneSampleRate / 50;
    static constexpr int kPieces = 5;
    // the times of packets that follow each other may be off by less
    static constexpr std::chrono::milliseconds kJump{20};

    std::optional<std::chrono::nanoseconds> read(const std::optional<std::chrono::nanoseconds>& time) const
    {
        const std::lock_guard lock{mutex_};
        return time;
    }

    static void hear(void* data, obs_source_t*, const audio_data* audio, bool)
    {
        auto& self = *static_cast<ToneWatch*>(data);
        const auto* samples = reinterpret_cast<const float*>(audio->data[0]);
        const std::lock_guard lock{self.mutex_};
        // silence and what is lost isn't handed over, so it only shows in the time
        const std::chrono::nanoseconds start{audio->timestamp};
        if (self.next_ && start - *self.next_ > kJump) {
            self.samples_.clear();
            self.in_a_row_ = 0;
        }
        self.next_ = start + std::chrono::nanoseconds{1s} * audio->frames / sentiment::test::kTestToneSampleRate;
        self.samples_.insert(self.samples_.end(), samples, samples + audio->frames);
        if (self.samples_.size() < kPiece) {
            return;
        }
        const std::chrono::nanoseconds time{audio->timestamp};
        const bool heard = sentiment::test::test_tone_level(self.samples_) > sentiment::test::kTestToneLevel / 4;
        self.samples_.clear();
        self.began_ = self.in_a_row_ == 0 ? time : self.began_;
        self.in_a_row_ = heard ? self.in_a_row_ + 1 : 0;
        if (self.in_a_row_ >= kPieces) {
            if (self.in_a_row_ == kPieces && self.last_ && self.began_ - *self.last_ > self.longest_break_.length) {
                self.longest_break_ = {self.began_ - *self.last_, *self.last_};
            }
            self.last_ = time;
            self.first_ = self.first_ ? self.first_ : self.began_;
        }
    }

    obs_source_t* source_;
    mutable std::mutex mutex_;
    std::vector<float> samples_;
    // when the next packet should start
    std::optional<std::chrono::nanoseconds> next_;
    // when the pieces with the tone up to now began, and how many there are
    std::chrono::nanoseconds began_{};
    int in_a_row_ = 0;
    std::optional<std::chrono::nanoseconds> first_;
    std::optional<std::chrono::nanoseconds> last_;
    Break longest_break_;
};

// the sound of the default output device, whoever plays it: what the desktop audio is measured against
class WholeSound {
public:
    WholeSound()
        : source_{obs_source_create_private("wasapi_output_capture", "sentiment test whole sound", nullptr)}
    {
        obs_source_inc_active(source_);
    }

    ~WholeSound()
    {
        obs_source_dec_active(source_);
        obs_source_release(source_);
    }

    WholeSound(const WholeSound&) = delete;
    WholeSound& operator=(const WholeSound&) = delete;

    // another reference to the source
    obs_source_t* source() const { return obs_source_get_ref(source_); }

private:
    obs_source_t* source_;
};

// a program may take long to start on a busy PC, which isn't what the tests are about
constexpr std::chrono::seconds kMostForAStart{8};

// how much of a new program's first sound may be missing from the desktop audio
constexpr std::chrono::milliseconds kMostMissing{2000};

// prints the longest break in the tone, and how long after the tone's start it was
std::chrono::nanoseconds show_longest_break(const char* where, const ToneWatch& watch)
{
    const auto [length, at] = watch.longest_break();
    const auto after = length > 0ns ? at - watch.first().value_or(at) : 0ns;
    std::cout << "longest break in " << where << ": " << length / 1ms << " ms, after " << after / 1ms << " ms" << std::endl;
    return length;
}

// waits until a program that was just started plays the tone, and then until the desktop audio has it.
// checks and prints how much was missing. both watches have to be there since before the start
void expect_heard_soon(const ToneWatch& whole, const ToneWatch& desktop)
{
    const auto started = std::chrono::steady_clock::now();
    const auto so_far = [started] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    };
    ASSERT_TRUE(whole.wait(kMostForAStart)) << "the program never played";
    // each line at once, so it is there too when the test is ended for taking too long
    std::cout << "the program played after: " << so_far() << " ms" << std::endl;
    ASSERT_TRUE(desktop.wait(kMostMissing + 1s)) << "the desktop audio doesn't have the program";
    const auto missing = std::chrono::duration_cast<std::chrono::milliseconds>(*desktop.first() - *whole.first());
    std::cout << "missing from the start: " << missing.count() << " ms (known after " << so_far() << " ms)" << std::endl;
    EXPECT_LT(missing, kMostMissing);
    // the two captures are timed up to some tens of milliseconds apart
    EXPECT_GT(missing, -100ms) << "something else was taken for the tone, so the number means nothing";
}

// the scene item on the video channel that holds the monitor, or nullptr; the caller releases
// nothing, as the item belongs to the scene
obs_sceneitem_t* monitor_item_on_video_channel()
{
    obs_source_t* source = obs_get_output_source(0);
    obs_scene_t* scene = source ? obs_scene_from_source(source) : nullptr;
    obs_sceneitem_t* item = nullptr;
    if (scene != nullptr) {
        obs_scene_enum_items(
            scene,
            [](obs_scene_t*, obs_sceneitem_t* found, void* result) {
                *static_cast<obs_sceneitem_t**>(result) = found;
                return false;
            },
            &item);
    }
    obs_source_release(source);
    return item;
}

} // namespace

// guards against: a monitor bigger or smaller than the video canvas being shown at its own size,
// so a 4K screen is cropped to its corner in a 1080p clip
// expected: the monitor sits in a scene item that scales it to fit the canvas (inner bounds the
// size of the canvas), centered, so any monitor shows whole at any canvas size
// how: capture at a canvas of 1280 x 720 and read the item's bounds back from libobs
TEST(CaptureSourcesTest, FitsTheMonitorToTheCanvas)
{
    const ObsContext context{VideoSettings{1280, 720, 30}};
    const CaptureSources sources{context, CaptureSettings{}};
    obs_sceneitem_t* item = monitor_item_on_video_channel();
    ASSERT_NE(item, nullptr);

    vec2 bounds{};
    obs_sceneitem_get_bounds(item, &bounds);
    vec2 position{};
    obs_sceneitem_get_pos(item, &position);
    EXPECT_EQ(obs_sceneitem_get_bounds_type(item), OBS_BOUNDS_SCALE_INNER);
    EXPECT_FLOAT_EQ(bounds.x, 1280.0f);
    EXPECT_FLOAT_EQ(bounds.y, 720.0f);
    EXPECT_FLOAT_EQ(position.x, 640.0f);
    EXPECT_FLOAT_EQ(position.y, 360.0f);
}

// guards against: clips of a monitor in HDR being black or washed out
// expected: the monitor is captured as SDR, also after another one was selected
// how: read the setting back from libobs, so it is checked without a monitor in HDR. what such a
// monitor looks like is only seen where one is on, in ObsEngineLiveTest's picture tests
TEST(CaptureSourcesTest, CapturesAMonitorInHdrAsSdr)
{
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    const auto forces_sdr = [] {
        obs_data_t* settings = obs_source_get_settings(obs_sceneitem_get_source(monitor_item_on_video_channel()));
        const bool forced = obs_data_get_bool(settings, "force_sdr");
        obs_data_release(settings);
        return forced;
    };
    ASSERT_NE(monitor_item_on_video_channel(), nullptr);
    EXPECT_TRUE(forces_sdr());
    for (const std::string& id : sentiment::obs::monitor_ids()) {
        sources.select_monitor(id);
        EXPECT_TRUE(forces_sdr()) << id;
    }
}

// the monitors libobs lists are the ones monitor_index counts in, each with a name that says what
// it is
TEST(CaptureSourcesTest, ListsTheMonitorsWithTheirNames)
{
    const ObsContext context{VideoSettings{}};
    const std::vector<std::string> names = sentiment::obs::monitor_names();
    ASSERT_FALSE(names.empty());
    for (const std::string& name : names) {
        EXPECT_FALSE(name.empty());
    }
}

TEST(CaptureSourcesTest, CapturesAMonitorAndPutsSourcesOnTheChannels)
{
    const ObsContext context{VideoSettings{}};
    const CaptureSources sources{context, CaptureSettings{}};
    EXPECT_TRUE(sources.has_video());
    EXPECT_TRUE(channel_has_source(0));
    EXPECT_TRUE(channel_has_source(1));
    EXPECT_TRUE(channel_has_source(2));
}

TEST(CaptureSourcesTest, TakesTheSourcesOffTheChannelsWhenDestroyed)
{
    const ObsContext context{VideoSettings{}};
    { const CaptureSources sources{context, CaptureSettings{}}; }
    EXPECT_FALSE(channel_has_source(0));
    EXPECT_FALSE(channel_has_source(1));
    EXPECT_FALSE(channel_has_source(2));
}

TEST(CaptureSourcesTest, LeavesOutTheMicrophoneWhenNoDeviceIsGiven)
{
    const ObsContext context{VideoSettings{}};
    CaptureSettings settings;
    settings.microphone_device_id.clear();
    const CaptureSources sources{context, settings};
    EXPECT_TRUE(channel_has_source(1));
    EXPECT_FALSE(channel_has_source(2));
}

// guards against: the microphone heard on the desktop audio track or the other way round, so turning
// one down in an editor doesn't, also after a device was turned off and on again, which creates its
// source anew
// expected: each source feeds the combined mix and its own, never the other's
// how: read the mixes from libobs, at the start and after switching each device off and on
TEST(CaptureSourcesTest, KeepsDesktopAudioAndMicrophoneInMixesOfTheirOwn)
{
    using namespace sentiment::obs;
    using sentiment::core::AudioKind;
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    const auto expect_own_mixes = [] {
        EXPECT_EQ(mixes_of_channel(1), 1u << kCombinedMix | 1u << kDesktopAudioMix);
        EXPECT_EQ(mixes_of_channel(2), 1u << kCombinedMix | 1u << kMicrophoneMix);
    };
    expect_own_mixes();
    for (const AudioKind kind : {AudioKind::desktop, AudioKind::microphone}) {
        sources.select_audio_device(kind, "");
        sources.select_audio_device(kind, "default");
    }
    expect_own_mixes();
}

// guards against: noise reduction that is set but not applied, that is lost when the microphone is
// turned off and on again (its source is created anew), or that touches the desktop audio
// expected: one noise filter on the microphone and none on desktop audio, before and after
// how: read the filters from libobs, at the start and after switching each device off and on
TEST(CaptureSourcesTest, ReducesNoiseOnTheMicrophoneOnly)
{
    using sentiment::core::AudioKind;
    const ObsContext context{VideoSettings{}};
    CaptureSettings settings;
    settings.microphone_noise_reduction = true;
    CaptureSources sources{context, settings};
    const std::vector<std::string> noise_filter{"noise_suppress_filter_v2"};
    EXPECT_EQ(filters_of_channel(2), noise_filter);
    EXPECT_TRUE(filters_of_channel(1).empty());
    for (const AudioKind kind : {AudioKind::desktop, AudioKind::microphone}) {
        sources.select_audio_device(kind, "");
        sources.select_audio_device(kind, "default");
    }
    EXPECT_EQ(filters_of_channel(2), noise_filter);
    EXPECT_TRUE(filters_of_channel(1).empty());
}

// guards against: a changed picture size leaving the monitor at the size of the old one, cropped or
// with bars around it
// expected: after the picture is set up anew the monitor is fitted to the new size
// how: capture at one size, change it and read the bounds back from libobs
TEST(CaptureSourcesTest, FitsTheMonitorToAChangedCanvas)
{
    ObsContext context{VideoSettings{1280, 720, 30}};
    CaptureSources sources{context, CaptureSettings{}};
    context.reset_video(VideoSettings{1920, 1080, 60});
    EXPECT_EQ(context.video(), (VideoSettings{1920, 1080, 60}));
    sources.fit_to_canvas();
    obs_sceneitem_t* item = monitor_item_on_video_channel();
    ASSERT_NE(item, nullptr);
    vec2 bounds{};
    obs_sceneitem_get_bounds(item, &bounds);
    vec2 position{};
    obs_sceneitem_get_pos(item, &position);
    EXPECT_FLOAT_EQ(bounds.x, 1920.0f);
    EXPECT_FLOAT_EQ(bounds.y, 1080.0f);
    EXPECT_FLOAT_EQ(position.x, 960.0f);
    EXPECT_FLOAT_EQ(position.y, 540.0f);
}

// guards against: noise reduction that can't be turned on or off while capturing, that is put on
// twice, or that is forgotten by a microphone that was off when it was changed
// expected: one filter when on and none when off, also on a microphone turned on afterwards
// how: read the filters from libobs after each change
TEST(CaptureSourcesTest, ChangesNoiseReductionWhileCapturing)
{
    using sentiment::core::AudioKind;
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    const std::vector<std::string> noise_filter{"noise_suppress_filter_v2"};
    sources.set_noise_reduction(true);
    sources.set_noise_reduction(true);
    EXPECT_EQ(filters_of_channel(2), noise_filter);
    sources.set_noise_reduction(false);
    EXPECT_TRUE(filters_of_channel(2).empty());

    sources.select_audio_device(AudioKind::microphone, "");
    sources.set_noise_reduction(true);
    sources.select_audio_device(AudioKind::microphone, "default");
    EXPECT_EQ(filters_of_channel(2), noise_filter);
}

TEST(CaptureSourcesTest, LeavesTheMicrophoneAsItIsByDefault)
{
    const ObsContext context{VideoSettings{}};
    const CaptureSources sources{context, CaptureSettings{}};
    EXPECT_TRUE(channel_has_source(2));
    EXPECT_TRUE(filters_of_channel(2).empty());
}

// guards against: the save sound ending up in the next clip
// expected: a tone this process plays is not in the desktop audio with exclude_own_sound, also after
// the device was changed and set back, and is there without it (or the test proves nothing)
// how: play a tone far too quiet and high to be heard, and measure it in what libobs captures.
// skipped where the tone isn't captured either way, as on a PC without an output device
TEST(CaptureSourcesTest, LeavesOutTheSoundOfTheEngineItself)
{
    using sentiment::core::AudioKind;
    if (!sentiment::obs::desktop_sound_source_available()) {
        GTEST_SKIP() << "this Windows can't leave a program's sound out";
    }
    const ObsContext context{VideoSettings{}};
    {
        const CaptureSources sources{context, CaptureSettings{}};
        if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
            GTEST_SKIP() << "the tone can't be captured on this machine";
        }
    }
    CaptureSettings settings;
    settings.exclude_own_sound = true;
    CaptureSources sources{context, settings};
    EXPECT_LT(tone_captured_on_channel(1), sentiment::test::kTestToneLevel / 20);
    sources.select_audio_device(AudioKind::desktop, "");
    sources.select_audio_device(AudioKind::desktop, "default");
    EXPECT_LT(tone_captured_on_channel(1), sentiment::test::kTestToneLevel / 20);
}

// guards against: a program's track that is silent, or has the sound of others, and a program that is
// in the desktop audio too, where it is heard as an echo
// expected: a tone this process plays is in the track of its own program, and in no other
// how: play a tone far too quiet and high to be heard, and measure it in what each source captures.
// skipped where the tone isn't in the desktop audio either, as on a PC without an output device
TEST(CaptureSourcesTest, CapturesTheSoundOfAChosenProgramAlone)
{
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    // dwm.exe runs wherever someone is signed in, and started nothing that plays the tone
    sources.set_app_sounds({sentiment::platform::executable_path().filename().string(), "dwm.exe"});
    EXPECT_GT(tone_captured_on_channel(3), sentiment::test::kTestToneLevel / 4);
    EXPECT_LT(tone_captured_on_channel(4), sentiment::test::kTestToneLevel / 20);
    EXPECT_LT(tone_captured_on_channel(1), sentiment::test::kTestToneLevel / 20);
}

// guards against: a clip without the game, because the desktop audio is put together from the programs
// that play, and one that has it twice
// expected: a tone that another program or its helper plays is in the desktop audio once, and in no
// program's track, although it began after the capture did
// how: play the quiet tone from a program that isn't chosen, by itself and from helpers, and compare when
// it is first in the desktop audio and in all of the PC's sound
TEST(CaptureSourcesTest, KeepsEveryOtherProgramInTheDesktopAudio)
{
    using sentiment::platform::ProcessHandle;
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    const WholeSound whole_sound;
    sources.set_app_sounds({"dwm.exe"});
    for (const std::wstring helpers : {L"0", L"1", L"2"}) {
        SCOPED_TRACE(testing::Message() << "helpers: " << helpers);
        // the tone before this one has to be over
        Sleep(500);
        const ToneWatch whole{whole_sound.source()};
        const ToneWatch desktop{obs_get_output_source(1)};
        ProcessHandle player =
            ProcessHandle::start(SENTIMENT_TEST_PROGRAM, {.arguments = {L"tone", helpers}, .end_with_parent = true});
        ASSERT_NO_FATAL_FAILURE(expect_heard_soon(whole, desktop));
        const double level = tone_heard_on_channel(1);
        EXPECT_GT(level, sentiment::test::kTestToneLevel / 4);
        EXPECT_LT(level, sentiment::test::kTestToneLevel * 1.5);
        EXPECT_LT(tone_heard_on_channel(3), sentiment::test::kTestToneLevel / 20);
        player.terminate();
        player.wait_for_exit(5s);
    }
}

// guards against: a clip without the game, which runs on its own: the engine didn't start it, and what
// did has ended
// expected: its tone is in the desktop audio once, though it began later, and in no program's track
// how: play the quiet tone from a program whose starter ended, and compare when it is first in the desktop
// audio and in all of the PC's sound. waits for its end, so that the next test doesn't hear it
TEST(CaptureSourcesTest, KeepsAProgramOfNoOneInTheDesktopAudio)
{
    using sentiment::platform::ProcessHandle;
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    const WholeSound whole_sound;
    sources.set_app_sounds({"dwm.exe"});
    Sleep(500);
    const ToneWatch whole{whole_sound.source()};
    const ToneWatch desktop{obs_get_output_source(1)};
    ProcessHandle starter = ProcessHandle::start(SENTIMENT_TEST_PROGRAM, {.arguments = {L"leave-tone"}});
    ASSERT_TRUE(starter.wait_for_exit(kMostForAStart));
    expect_heard_soon(whole, desktop);
    const double level = tone_heard_on_channel(1);
    EXPECT_GT(level, sentiment::test::kTestToneLevel / 4);
    EXPECT_LT(level, sentiment::test::kTestToneLevel * 1.5);
    EXPECT_LT(tone_heard_on_channel(3), sentiment::test::kTestToneLevel / 20);
    // it plays for 10 seconds
    for (int i = 0; i < 24; ++i) {
        const auto last = whole.last();
        Sleep(500);
        if (last && whole.last() == last) {
            break;
        }
    }
}

// guards against: a game that is missing from a clip from the moment it starts a chosen program, as by a
// click on a link, or that is cut for a moment then
// expected: its tone is in the desktop audio before and after that, without a break
// how: a program that plays the quiet tone and starts another one after 4 seconds, which is chosen
TEST(CaptureSourcesTest, KeepsAGameThatStartsAChosenProgram)
{
    using sentiment::platform::ProcessHandle;
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    const WholeSound whole_sound;
    sources.set_app_sounds({"ping.exe"});
    Sleep(500);
    const ToneWatch whole{whole_sound.source()};
    const ToneWatch desktop{obs_get_output_source(1)};
    wchar_t folder[MAX_PATH]{};
    ::GetSystemDirectoryW(folder, MAX_PATH);
    const std::filesystem::path other = std::filesystem::path{folder} / L"ping.exe";
    ProcessHandle player = ProcessHandle::start(
        SENTIMENT_TEST_PROGRAM,
        {.arguments = {L"play-and-start", L"tone", other.wstring(), L"-n", L"30", L"127.0.0.1"}, .end_with_parent = true});
    ASSERT_NO_FATAL_FAILURE(expect_heard_soon(whole, desktop));
    // the other one starts after 4 seconds and is found within 2 more
    Sleep(6500);
    const auto processes = sentiment::platform::list_processes();
    ASSERT_TRUE(std::any_of(processes.begin(), processes.end(), [&player](const auto& process) {
        return process.parent_id == player.id() && sentiment::platform::same_program_name(process.program, "ping.exe");
    })) << "it didn't start the other program";
    const double level = tone_heard_on_channel(1);
    EXPECT_GT(level, sentiment::test::kTestToneLevel / 2);
    EXPECT_LT(level, sentiment::test::kTestToneLevel * 1.5);
    // a break that the whole sound has too is the player's
    const std::chrono::nanoseconds of_player = show_longest_break("the whole sound", whole);
    EXPECT_LT(show_longest_break("the desktop audio", desktop), of_player + 100ms);
    player.terminate();
    player.wait_for_exit(5s);
}

// guards against: a browser that a game opened being heard twice, in its own track and in the desktop
// audio, as Windows's capture of the game has what the game started
// expected: it is in its own track, and in the desktop audio only if its first process plays by itself.
// that is the price for the game's sound, and shows that the game is captured while the browser runs
// how: a program that plays silence and starts a copy of itself under another name, which is chosen and
// plays the quiet tone from a helper, as browsers do, or by itself
TEST(CaptureSourcesTest, KeepsAProgramThatAGameStartedInItsOwnTrack)
{
    using sentiment::platform::ProcessHandle;
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    const std::filesystem::path program{SENTIMENT_TEST_PROGRAM};
    const std::filesystem::path browser = program.parent_path() / "sentiment-test-browser.exe";
    std::filesystem::copy_file(program, browser, std::filesystem::copy_options::overwrite_existing);
    const WholeSound whole_sound;
    sources.set_app_sounds({browser.filename().string()});
    for (const std::wstring helpers : {L"1", L"0"}) {
        SCOPED_TRACE(testing::Message() << "helpers: " << helpers);
        Sleep(500);
        const ToneWatch whole{whole_sound.source()};
        ProcessHandle game = ProcessHandle::start(
            program,
            {.arguments = {L"play-and-start", L"silence", browser.wstring(), L"tone", helpers}, .end_with_parent = true});
        ASSERT_TRUE(whole.wait(4s + kMostForAStart)) << "the browser never played";
        // it is found within 2 seconds
        Sleep(2500);
        EXPECT_GT(tone_heard_on_channel(3), sentiment::test::kTestToneLevel / 2);
        const double level = tone_heard_on_channel(1);
        if (helpers == L"0") {
            EXPECT_GT(level, sentiment::test::kTestToneLevel / 2) << "the game isn't captured";
        } else {
            EXPECT_LT(level, sentiment::test::kTestToneLevel / 20) << "the browser is heard twice";
        }
        game.terminate();
        game.wait_for_exit(5s);
    }
    // Windows lets go of the file only once the last copy has ended
    std::error_code error;
    for (int i = 0; i < 50 && !std::filesystem::remove(browser, error) && error; ++i) {
        Sleep(100);
    }
    EXPECT_FALSE(std::filesystem::exists(browser));
}

// guards against: a hole in the game's sound whenever another program starts to play, as finding out who
// plays and opening a capture can take a while on a busy PC
// expected: the tone goes on without a break
// how: the capture of a silent program and one that plays the quiet tone, which gets its answer to what
// there is to capture 400 ms late, once
TEST(CaptureSourcesTest, KeepsTheSoundWhileItLooksForPrograms)
{
    using sentiment::platform::ProcessHandle;
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    const std::filesystem::path program{SENTIMENT_TEST_PROGRAM};
    ProcessHandle silent = ProcessHandle::start(
        program, {.arguments = {L"play-and-start", L"silence", program.wstring(), L"sleep"}, .end_with_parent = true});
    ProcessHandle player = ProcessHandle::start(program, {.arguments = {L"tone", L"0"}, .end_with_parent = true});
    obs_source_t* source =
        obs_source_create_private(sentiment::obs::kDividedSoundSourceId, "sentiment test sound", nullptr);
    ASSERT_NE(source, nullptr);
    {
        // releases the source
        const ToneWatch heard{source};
        std::atomic<bool> late{false};
        const sentiment::obs::ProcessSoundCapture capture{
            source, "the test's sound",
            {.find =
                 [&] {
                     if (late.exchange(false)) {
                         Sleep(400);
                     }
                     return sentiment::obs::WantedSound{sentiment::obs::ProcessSound::only, {silent.id(), player.id()}};
                 },
             .look_delay = 200ms}};
        ASSERT_TRUE(heard.wait(kMostForAStart)) << "the tone wasn't captured";
        Sleep(1000);
        const std::chrono::nanoseconds before = show_longest_break("the capture before", heard);
        late = true;
        Sleep(2000);
        EXPECT_LT(show_longest_break("the capture", heard), before + 100ms);
    }
    player.terminate();
    silent.terminate();
    player.wait_for_exit(5s);
    silent.wait_for_exit(5s);
}

// guards against: a silent track for a program whose sound comes from a helper of a helper, which
// Windows doesn't count to the program, and the sound of a nearer one twice
// expected: the tone is in the track once, whichever helper plays it
// how: a program that plays the quiet tone itself, from a helper, and from one two and three steps away
TEST(CaptureSourcesTest, CapturesTheSoundOfEveryHelperOfAProgram)
{
    using sentiment::platform::ProcessHandle;
    if (!sentiment::obs::process_sound_available()) {
        GTEST_SKIP() << "this Windows can't capture one program's sound";
    }
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    if (tone_captured_on_channel(1) < sentiment::test::kTestToneLevel / 4) {
        GTEST_SKIP() << "the tone can't be captured on this machine";
    }
    const WholeSound whole_sound;
    const std::filesystem::path program{SENTIMENT_TEST_PROGRAM};
    for (const std::wstring helpers : {L"0", L"1", L"2", L"3"}) {
        SCOPED_TRACE(testing::Message() << "helpers: " << helpers);
        Sleep(500);
        const ToneWatch whole{whole_sound.source()};
        ProcessHandle player = ProcessHandle::start(program, {.arguments = {L"tone", helpers}, .end_with_parent = true});
        // every copy has started by then, so the first look finds them
        ASSERT_TRUE(whole.wait(kMostForAStart)) << "the program never played";
        sources.set_app_sounds({program.filename().string()});
        Sleep(700);
        const double level = tone_heard_on_channel(3);
        EXPECT_GT(level, sentiment::test::kTestToneLevel / 4);
        EXPECT_LT(level, sentiment::test::kTestToneLevel * 1.5);
        EXPECT_LT(tone_heard_on_channel(1), sentiment::test::kTestToneLevel / 20);
        sources.set_app_sounds({});
        player.terminate();
        player.wait_for_exit(5s);
    }
}

// guards against: a program's sound twice in the mix of everything, or still captured in standby or
// after its track was taken away
// expected: each program's source feeds only its own mix, and goes and comes with the other sounds
// how: read the channels after each change, for programs that don't run
TEST(CaptureSourcesTest, KeepsEachProgramInAMixOfItsOwn)
{
    const ObsContext context{VideoSettings{}};
    CaptureSources sources{context, CaptureSettings{}};
    EXPECT_FALSE(channel_has_source(3));
    sources.set_app_sounds({"sentiment none a.exe", "sentiment none b.exe"});
    const auto expect_both = [] {
        EXPECT_EQ(mixes_of_channel(3), 1u << sentiment::obs::kFirstAppMix);
        EXPECT_EQ(mixes_of_channel(4), 1u << (sentiment::obs::kFirstAppMix + 1));
        EXPECT_FALSE(channel_has_source(5));
    };
    expect_both();
    sources.set_sound(false);
    EXPECT_FALSE(channel_has_source(3));
    EXPECT_FALSE(channel_has_source(4));
    sources.set_sound(true);
    expect_both();
    sources.set_app_sounds({});
    EXPECT_FALSE(channel_has_source(3));
    EXPECT_FALSE(channel_has_source(4));
}

// guards against: a chosen device being ignored because the capture of all devices stays in place
// expected: the default uses the source that leaves the engine out, a chosen device libobs's own,
// and back
// how: read the type of the source on the channel after each choice
TEST(CaptureSourcesTest, CapturesAChosenDeviceItselfWhileLeavingItsOwnSoundOut)
{
    using sentiment::core::AudioKind;
    const auto type_on_channel = [] {
        obs_source_t* source = obs_get_output_source(1);
        const std::string id = source != nullptr ? obs_source_get_id(source) : "";
        obs_source_release(source);
        return id;
    };
    const ObsContext context{VideoSettings{}};
    CaptureSettings settings;
    settings.exclude_own_sound = true;
    CaptureSources sources{context, settings};
    EXPECT_EQ(type_on_channel(), sentiment::obs::kDesktopSoundSourceId);
    sources.select_audio_device(AudioKind::desktop, "a device");
    EXPECT_EQ(type_on_channel(), "wasapi_output_capture");
    sources.select_audio_device(AudioKind::desktop, "default");
    EXPECT_EQ(type_on_channel(), sentiment::obs::kDesktopSoundSourceId);

    // and while capturing: only the default device depends on it
    sources.set_exclude_own_sound(false);
    EXPECT_EQ(type_on_channel(), "wasapi_output_capture");
    sources.set_exclude_own_sound(true);
    EXPECT_EQ(type_on_channel(), sentiment::obs::kDesktopSoundSourceId);
    EXPECT_EQ(mixes_of_channel(1), 1u << sentiment::obs::kCombinedMix | 1u << sentiment::obs::kDesktopAudioMix);
    sources.select_audio_device(AudioKind::desktop, "a device");
    sources.set_exclude_own_sound(false);
    EXPECT_EQ(type_on_channel(), "wasapi_output_capture");
    EXPECT_EQ(sources.audio_device(AudioKind::desktop), "a device");

    // with a program beside it, any device's sound is divided, until the program is taken away
    if (sentiment::obs::process_sound_available()) {
        sources.set_app_sounds({"sentiment none.exe"});
        EXPECT_EQ(type_on_channel(), sentiment::obs::kDividedSoundSourceId);
        EXPECT_EQ(mixes_of_channel(1), 1u << sentiment::obs::kCombinedMix | 1u << sentiment::obs::kDesktopAudioMix);
        sources.select_audio_device(AudioKind::desktop, "");
        EXPECT_FALSE(channel_has_source(1));
        EXPECT_TRUE(channel_has_source(3));
        sources.select_audio_device(AudioKind::desktop, "default");
        EXPECT_EQ(type_on_channel(), sentiment::obs::kDividedSoundSourceId);
        sources.set_app_sounds({});
        EXPECT_EQ(type_on_channel(), "wasapi_output_capture");
    }
}

// guards against: an engine that starts without a screen to capture and later hands the user
// clips with nothing in them. failing at startup is the default, so it can't happen unasked
// expected: a missing monitor throws, naming the monitor, and leaves nothing on the channels
// how: ask for a monitor index no machine has
TEST(CaptureSourcesTest, FailsWhenTheMonitorIsMissingByDefault)
{
    const ObsContext context{VideoSettings{}};
    CaptureSettings settings;
    settings.monitor_index = kMissingMonitor;
    try {
        const CaptureSources sources{context, settings};
        FAIL() << "expected an exception";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string{error.what()}.find("monitor 99"), std::string::npos) << error.what();
    }
    EXPECT_FALSE(channel_has_source(1));
}

// guards against: the black video setting silently doing nothing or failing, which would leave
// users who chose it without recordings; and doing it without a trace in the log
// expected: no exception, no video, the audio still captured, and a log line that says why
// how: ask for a missing monitor with black_video allowed
TEST(CaptureSourcesTest, KeepsGoingWithBlackVideoWhenAllowed)
{
    LogCapture log;
    const ObsContext context{VideoSettings{}, log.handler()};
    CaptureSettings settings;
    settings.monitor_index = kMissingMonitor;
    settings.missing_video = MissingVideo::black_video;
    const CaptureSources sources{context, settings};
    EXPECT_FALSE(sources.has_video());
    EXPECT_FALSE(channel_has_source(0));
    EXPECT_TRUE(channel_has_source(1));
    EXPECT_TRUE(log.contains("recording black video"));
}

// guards against: sources leaking past shutdown (see ObsContextTest.ShutdownLeavesNothingBehind)
// expected: no "were remaining" line and libobs's allocation count back where it started
// how: create and destroy sources, once with a monitor and once with black video
TEST(CaptureSourcesTest, LeavesNothingBehind)
{
    const long allocations_before = bnum_allocs();
    LogCapture log;
    {
        const ObsContext context{VideoSettings{}, log.handler()};
        {
            CaptureSources with_monitor{context, CaptureSettings{}};
            with_monitor.set_app_sounds({"sentiment none.exe"});
        }
        CaptureSettings settings;
        settings.microphone_noise_reduction = true;
        settings.exclude_own_sound = true;
        settings.monitor_index = kMissingMonitor;
        settings.missing_video = MissingVideo::black_video;
        const CaptureSources black{context, settings};
    }
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

// XXX(shutdown-destroy-queue-order): tests the workaround; once OBS fixes obs_shutdown it stays as a plain check
// guards against: a released monitor source not being fully destroyed before libobs shuts down.
// monitor_capture queues its cleanup on the graphics thread without waiting, and obs_shutdown
// waits for the graphics thread before the destruction thread, so the cleanup can arrive too late
// to run; that leaks the capture and leaves libobs-winrt loaded. ObsContext waits for it before
// shutting libobs down
// expected: after everything is destroyed, libobs-winrt is no longer loaded in the process
// how: stall libobs's destruction thread for 300 ms just before the monitor source is released,
// which makes the late arrival certain instead of a race, then ask Windows for the library
TEST(CaptureSourcesTest, LeavesNoCaptureLibraryLoaded)
{
    {
        const ObsContext context{VideoSettings{}};
        const CaptureSources sources{context, CaptureSettings{}};
        ASSERT_TRUE(sources.has_video());
        obs_queue_task(OBS_TASK_DESTROY, [](void*) { Sleep(300); }, nullptr, false);
    }
    EXPECT_EQ(GetModuleHandleA("libobs-winrt.dll"), nullptr);
}

TEST(EncoderSetTest, CreatesAnH264VideoEncoderAndAnEncoderForEachAudioTrack)
{
    const ObsContext context{VideoSettings{}};
    const EncoderSet encoders{context};
    EXPECT_NE(encoders.video(), nullptr);
    ASSERT_EQ(encoders.audio().size(), 2u);
    EXPECT_EQ(obs_encoder_get_mixer_index(encoders.audio()[0]), sentiment::obs::kDesktopAudioMix);
    EXPECT_EQ(obs_encoder_get_mixer_index(encoders.audio()[1]), sentiment::obs::kMicrophoneMix);
    const std::string id{encoders.video_encoder_id()};
    EXPECT_TRUE(id == "obs_nvenc_h264_tex" || id == "h264_texture_amf" || id == "obs_qsv11_v2" || id == "obs_x264")
        << id;
    EXPECT_STREQ(obs_encoder_get_codec(encoders.video()), "h264");
    for (obs_encoder_t* encoder : encoders.audio()) {
        EXPECT_STREQ(obs_encoder_get_codec(encoder), "aac");
    }
}

TEST(EncoderSetTest, EncodesATrackForEachChosenProgram)
{
    const ObsContext context{VideoSettings{}};
    EncoderSettings settings;
    settings.app_audio_tracks = {"a.exe", "b.exe", "c.exe"};
    const EncoderSet encoders{context, settings};
    ASSERT_EQ(encoders.audio().size(), 5u);
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(obs_encoder_get_mixer_index(encoders.audio()[2 + i]), sentiment::obs::kFirstAppMix + i);
    }
}

TEST(EncoderSetTest, EncodesOneMixOfBothWhenTracksAreNotSeparate)
{
    const ObsContext context{VideoSettings{}};
    EncoderSettings settings;
    settings.separate_audio_tracks = false;
    const EncoderSet encoders{context, settings};
    ASSERT_EQ(encoders.audio().size(), 1u);
    EXPECT_EQ(obs_encoder_get_mixer_index(encoders.audio()[0]), sentiment::obs::kCombinedMix);
}

// guards against: a start failure with a hardware encoder (no free encoder session, say) having
// nothing to fall back to, so the user gets no recording on a PC that can record with x264
// expected: stepping down ends at x264, always works, and then reports that nothing is left while
// keeping the working encoder
// how: step down until it refuses, then once more
TEST(EncoderSetTest, SteppingDownEndsAtSoftwareAndStaysThere)
{
    const ObsContext context{VideoSettings{}};
    EncoderSet encoders{context};
    int steps = 0;
    while (encoders.use_next_video_encoder()) {
        ASSERT_LT(++steps, 4);
        ASSERT_NE(encoders.video(), nullptr);
    }
    EXPECT_EQ(encoders.video_encoder_id(), "obs_x264");
    EXPECT_NE(encoders.video(), nullptr);
    EXPECT_FALSE(encoders.use_next_video_encoder());
    EXPECT_EQ(encoders.video_encoder_id(), "obs_x264");
}

TEST(EncoderSetTest, ChangesTheVideoBitrateAndKeepsItForTheNextEncoder)
{
    const ObsContext context{VideoSettings{}};
    EncoderSet encoders{context};
    const auto bitrate = [&encoders] {
        obs_data_t* settings = obs_encoder_get_settings(encoders.video());
        const auto kbps = obs_data_get_int(settings, "bitrate");
        obs_data_release(settings);
        return kbps;
    };
    encoders.set_video_bitrate(3000);
    EXPECT_EQ(bitrate(), 3000);
    EXPECT_EQ(encoders.settings().video_bitrate_kbps, 3000u);
    while (encoders.use_next_video_encoder()) {
        EXPECT_EQ(bitrate(), 3000);
    }
}

// guards against: disabling every hardware vendor still leaving a hardware encoder in use
// expected: the video encoder is x264, with nothing to step down to
// how: create the set with all three vendors disabled
TEST(EncoderSetTest, UsesSoftwareWhenEveryHardwareVendorIsDisabled)
{
    const ObsContext context{VideoSettings{}};
    EncoderSettings settings;
    settings.disabled_vendors = {EncoderVendor::nvidia, EncoderVendor::amd, EncoderVendor::intel};
    EncoderSet encoders{context, settings};
    EXPECT_EQ(encoders.video_encoder_id(), "obs_x264");
    EXPECT_FALSE(encoders.use_next_video_encoder());
}

TEST(EncoderSetTest, LeavesNothingBehind)
{
    const long allocations_before = bnum_allocs();
    LogCapture log;
    {
        const ObsContext context{VideoSettings{}, log.handler()};
        EncoderSet encoders{context};
        while (encoders.use_next_video_encoder()) {
        }
    }
    EXPECT_FALSE(log.contains("were remaining"));
    EXPECT_EQ(bnum_allocs(), allocations_before);
}

// guards against: the engine and the overlay naming monitors differently, so that a chosen or
// captured monitor can't be found
// expected: libobs and platform::list_monitors give the same ids in the same order
// how: ask both while libobs runs
TEST(CaptureSourcesTest, NamesMonitorsAsThePlatformDoes)
{
    const sentiment::obs::ObsContext context{sentiment::obs::VideoSettings{}};
    std::vector<std::string> expected;
    for (const auto& monitor : sentiment::platform::list_monitors()) {
        expected.push_back(monitor.id);
    }
    ASSERT_FALSE(expected.empty());
    EXPECT_EQ(sentiment::obs::monitor_ids(), expected);
}

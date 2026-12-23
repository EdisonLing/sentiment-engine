// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/clip_sound_listener.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace sentiment::app {

namespace {

constexpr int kSampleRate = 48000;

// how loud the loudest sample is, of 1: noticeable next to a game without being startling
constexpr double kPeak = 0.25;

// a note: when it starts, its pitch, how fast it fades and how loud it is next to the others
struct Note {
    double start_seconds;
    double hertz;
    double fade_seconds;
    double level;
};

// the notes of each sound; harmonics are notes of their own
std::vector<Note> notes_of(core::SaveSound sound)
{
    switch (sound) {
    case core::SaveSound::chime:
        return {{0.0, 880.0, 0.07, 1.0}, {0.0, 1760.0, 0.04, 0.2}, {0.09, 1318.5, 0.11, 1.0}, {0.09, 2637.0, 0.05, 0.2}};
    case core::SaveSound::pop:
        return {{0.0, 520.0, 0.025, 1.0}, {0.0, 260.0, 0.035, 0.7}};
    case core::SaveSound::bell:
        return {{0.0, 1046.5, 0.18, 1.0}, {0.0, 2093.0, 0.10, 0.4}, {0.0, 2825.6, 0.06, 0.25}};
    case core::SaveSound::shutter:
        return {{0.0, 2400.0, 0.004, 1.0}, {0.0, 1300.0, 0.006, 0.8}, {0.07, 1900.0, 0.005, 0.8}, {0.07, 900.0, 0.008, 0.8}};
    case core::SaveSound::off:
        break;
    }
    throw std::invalid_argument{"there is no sound to make"};
}

// appends a number as WAV stores it, lowest byte first
void append(std::vector<std::byte>& bytes, std::uint32_t value, int size)
{
    for (int i = 0; i < size; ++i) {
        bytes.push_back(static_cast<std::byte>(value >> (8 * i) & 0xff));
    }
}

// appends a four-letter chunk name
void append(std::vector<std::byte>& bytes, std::string_view name)
{
    for (const char letter : name) {
        bytes.push_back(static_cast<std::byte>(letter));
    }
}

} // namespace

// each note rises over 2 ms, so it doesn't click, and has faded to nothing by the end
std::vector<std::byte> make_save_sound(core::SaveSound sound)
{
    const std::vector<Note> notes = notes_of(sound);
    double seconds = 0;
    for (const Note& note : notes) {
        seconds = std::max(seconds, note.start_seconds + 7 * note.fade_seconds);
    }
    std::vector<double> samples(static_cast<std::size_t>(seconds * kSampleRate));
    double loudest = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        for (const Note& note : notes) {
            const double t = static_cast<double>(i) / kSampleRate - note.start_seconds;
            if (t >= 0) {
                samples[i] += note.level * std::min(t / 0.002, 1.0) * std::exp(-t / note.fade_seconds) *
                              std::sin(2 * std::numbers::pi * note.hertz * t);
            }
        }
        loudest = std::max(loudest, std::abs(samples[i]));
    }

    const auto data_size = static_cast<std::uint32_t>(samples.size() * 2);
    std::vector<std::byte> wav;
    append(wav, "RIFF");
    append(wav, 36 + data_size, 4);
    append(wav, "WAVEfmt ");
    append(wav, 16, 4);
    // PCM, one channel
    append(wav, 1, 2);
    append(wav, 1, 2);
    append(wav, kSampleRate, 4);
    append(wav, kSampleRate * 2, 4);
    append(wav, 2, 2);
    append(wav, 16, 2);
    append(wav, "data");
    append(wav, data_size, 4);
    for (const double sample : samples) {
        const auto value = static_cast<std::int16_t>(std::lround(sample / loudest * kPeak * 32767));
        append(wav, static_cast<std::uint16_t>(value), 2);
    }
    return wav;
}

ClipSoundListener::ClipSoundListener(const core::Engine& engine, std::function<void()> play)
    : engine_{engine}
    , play_{std::move(play)}
{
}

// the clip is already written, so only later ones could hold the sound
void ClipSoundListener::on_clip_saved(const core::ClipInfo& /*clip*/)
{
    if (stays_out_of_clips()) {
        play_();
    }
}

// Windows plays the sound on its default device
bool ClipSoundListener::stays_out_of_clips() const
{
    const std::string captured = engine_.status().desktop_audio;
    if (captured == core::kNoAudioDevice || captured == core::kDefaultAudioDevice) {
        return true;
    }
    const std::vector<core::AudioDevice> devices = engine_.audio_devices(core::AudioKind::desktop);
    return std::none_of(devices.begin(), devices.end(), [&captured](const core::AudioDevice& device) {
        return device.is_default && device.id == captured;
    });
}

} // namespace sentiment::app

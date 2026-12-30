// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace sentiment::test {

// a tone that can be measured in captured sound but not heard: near the top of hearing and 68 dB
// below full volume
inline constexpr double kTestToneHertz = 18000;
inline constexpr double kTestToneLevel = 0.0004;
inline constexpr int kTestToneSampleRate = 48000;

// how many bytes of the WAV file come before the samples
inline constexpr std::ptrdiff_t kTestToneHeader = 44;

// the tone as a WAV file (48 kHz, mono, 32-bit float)
inline std::vector<std::byte> make_test_tone(std::chrono::milliseconds length)
{
    std::vector<std::byte> wav;
    const auto append = [&wav](const auto& value) {
        const auto* bytes = reinterpret_cast<const std::byte*>(&value);
        wav.insert(wav.end(), bytes, bytes + sizeof(value));
    };
    const auto samples = static_cast<std::uint32_t>(length.count() * kTestToneSampleRate / 1000);
    const std::uint32_t size = samples * 4;
    append(std::uint32_t{0x46464952}); // RIFF
    append(36 + size);
    append(std::uint32_t{0x45564157}); // WAVE
    append(std::uint32_t{0x20746d66}); // fmt
    append(std::uint32_t{16});
    append(std::uint16_t{3}); // float
    append(std::uint16_t{1});
    append(std::uint32_t{kTestToneSampleRate});
    append(std::uint32_t{kTestToneSampleRate * 4});
    append(std::uint16_t{4});
    append(std::uint16_t{32});
    append(std::uint32_t{0x61746164}); // data
    append(size);
    for (std::uint32_t i = 0; i < samples; ++i) {
        append(static_cast<float>(kTestToneLevel *
                                  std::sin(2 * std::numbers::pi * kTestToneHertz * i / kTestToneSampleRate)));
    }
    return wav;
}

// how loud the tone is in the samples, whatever else is in them; kTestToneLevel when all of it is
inline double test_tone_level(const std::vector<float>& samples)
{
    double real = 0;
    double imaginary = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double angle = 2 * std::numbers::pi * kTestToneHertz * static_cast<double>(i) / kTestToneSampleRate;
        real += samples[i] * std::cos(angle);
        imaginary += samples[i] * std::sin(angle);
    }
    return samples.empty() ? 0 : 2 * std::hypot(real, imaginary) / static_cast<double>(samples.size());
}

} // namespace sentiment::test

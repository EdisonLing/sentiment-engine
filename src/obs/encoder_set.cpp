// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/encoder_set.hpp"

#include "obs/app_audio.hpp"
#include "obs/audio_mixes.hpp"
#include "obs/encoder_choice.hpp"
#include "obs/obs_context.hpp"

#include <obs.h>

#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace sentiment::obs {

namespace {

// the ids of the H.264 video encoders libobs offers
std::vector<std::string> available_h264_encoders()
{
    std::vector<std::string> ids;
    const char* id = nullptr;
    for (std::size_t i = 0; obs_enum_encoder_types(i, &id); ++i) {
        const char* codec = obs_get_encoder_codec(id);
        if (obs_get_encoder_type(id) == OBS_ENCODER_VIDEO && codec != nullptr && std::string_view{codec} == "h264") {
            ids.emplace_back(id);
        }
    }
    return ids;
}

// one constant-bitrate AAC encoder of the libobs mix; the name is the track's title in the files.
// throws if libobs can't create it
EncoderPtr create_audio_encoder(const char* title, std::size_t mix, std::uint32_t bitrate_kbps)
{
    obs_data_t* audio_settings = obs_data_create();
    obs_data_set_int(audio_settings, "bitrate", bitrate_kbps);
    EncoderPtr encoder{obs_audio_encoder_create("ffmpeg_aac", title, audio_settings, mix, nullptr)};
    obs_data_release(audio_settings);
    if (!encoder) {
        throw std::runtime_error{"libobs can't create the AAC audio encoder"};
    }
    obs_encoder_set_audio(encoder.get(), obs_get_audio());
    return encoder;
}

} // namespace

// releases the encoder
void EncoderRelease::operator()(obs_encoder* encoder) const noexcept
{
    obs_encoder_release(encoder);
}

// the video encoder is the first candidate libobs creates; the audio encoders must exist
EncoderSet::EncoderSet(const ObsContext& /*context*/, const EncoderSettings& settings)
    : settings_{settings},
      candidates_{video_encoder_candidates(available_h264_encoders(), settings.disabled_vendors)}
{
    while (current_ < candidates_.size() && !(video_ = create_video_encoder(candidates_[current_]))) {
        ++current_;
    }
    if (!video_) {
        throw std::runtime_error{"libobs offers no H.264 video encoder that can be created"};
    }

    // which hardware, if any, is doing the work is the first question about a performance report
    std::cout << "video encoder: " << candidates_[current_] << std::endl;

    if (settings_.separate_audio_tracks) {
        audio_.push_back(
            create_audio_encoder(desktop_track_title(settings_), kDesktopAudioMix, settings_.audio_bitrate_kbps));
        audio_.push_back(create_audio_encoder("Microphone", kMicrophoneMix, settings_.audio_bitrate_kbps));
        std::size_t mix = kFirstAppMix;
        for (const std::string& program : app_tracks(settings_)) {
            audio_.push_back(
                create_audio_encoder(app_track_title(program).c_str(), mix++, settings_.audio_bitrate_kbps));
        }
    } else {
        audio_.push_back(create_audio_encoder("Audio", kCombinedMix, settings_.audio_bitrate_kbps));
    }
}

// members release themselves
EncoderSet::~EncoderSet() = default;

// the id in use
std::string_view EncoderSet::video_encoder_id() const
{
    return candidates_[current_];
}

// tries the candidates after the current one
bool EncoderSet::use_next_video_encoder()
{
    for (std::size_t next = current_ + 1; next < candidates_.size(); ++next) {
        if (EncoderPtr encoder = create_video_encoder(candidates_[next])) {
            video_ = std::move(encoder);
            current_ = next;
            std::cout << "video encoder: " << candidates_[current_] << " (the one before failed)" << std::endl;
            return true;
        }
    }
    return false;
}

// applies the settings it already has. libobs does it on the encoder's thread before the next frame
void EncoderSet::request_keyframe()
{
    if (makes_keyframe_on_update(video_encoder_id())) {
        obs_encoder_update(video_.get(), nullptr);
    }
}

// libobs applies it on the encoder's thread before the next frame, or when the encoder starts
void EncoderSet::set_video_bitrate(std::uint32_t kbps)
{
    settings_.video_bitrate_kbps = kbps;
    obs_data_t* changed = obs_data_create();
    obs_data_set_int(changed, "bitrate", kbps);
    obs_encoder_update(video_.get(), changed);
    obs_data_release(changed);
}

// the video encoder, for outputs
obs_encoder* EncoderSet::video() const
{
    return video_.get();
}

// the audio encoders, for outputs
std::vector<obs_encoder*> EncoderSet::audio() const
{
    std::vector<obs_encoder*> encoders;
    encoders.reserve(audio_.size());
    for (const EncoderPtr& encoder : audio_) {
        encoders.push_back(encoder.get());
    }
    return encoders;
}

// one constant-bitrate H.264 encoder with a keyframe every kKeyframeInterval, using the settings that
// libobs's H.264 encoders share; keys an encoder doesn't know are ignored
EncoderPtr EncoderSet::create_video_encoder(std::string_view id) const
{
    obs_data_t* video_settings = obs_data_create();
    obs_data_set_string(video_settings, "rate_control", "CBR");
    obs_data_set_int(video_settings, "bitrate", settings_.video_bitrate_kbps);
    obs_data_set_int(video_settings, "keyint_sec", kKeyframeInterval.count());
    EncoderPtr encoder{
        obs_video_encoder_create(std::string{id}.c_str(), "sentiment video encoder", video_settings, nullptr)};
    obs_data_release(video_settings);
    if (encoder) {
        obs_encoder_set_video(encoder.get(), obs_get_video());
    }
    return encoder;
}

} // namespace sentiment::obs

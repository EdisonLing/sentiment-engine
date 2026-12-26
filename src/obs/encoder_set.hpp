// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "obs/encoder_choice.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct obs_encoder;

namespace sentiment::obs {

class ObsContext;

// the time from one video keyframe to the next. a clip can only begin at one
inline constexpr std::chrono::seconds kKeyframeInterval{2};

// what the encoders produce
struct EncoderSettings {
    std::uint32_t video_bitrate_kbps = 8000;
    // of each audio track
    std::uint32_t audio_bitrate_kbps = 160;
    // desktop audio and microphone as two tracks, so each can be changed later; false for one track
    // with both mixed
    bool separate_audio_tracks = true;
    // the programs whose sound also gets a track of its own, by file name (Discord.exe): at most
    // kMaxAppTracks, after the other two, and only with separate_audio_tracks
    std::vector<std::string> app_audio_tracks;
    // hardware encoders never to use, e.g. when one keeps failing on this PC
    std::vector<EncoderVendor> disabled_vendors;

    bool operator==(const EncoderSettings&) const = default;
};

// releases a libobs encoder
struct EncoderRelease {
    void operator()(obs_encoder* encoder) const noexcept;
};

using EncoderPtr = std::unique_ptr<obs_encoder, EncoderRelease>;

// the H.264 video encoder and an AAC encoder for each audio track, shared by the replay buffer and recordings
// so their frames are encoded once. the video encoder is the best one libobs offers (see
// video_encoder_candidates); creating one doesn't prove it works, so use_next_video_encoder lets
// the engine step down to the next when starting an output with it fails
class EncoderSet {
public:
    // creates the encoders and connects them to libobs's video and audio; the context proves libobs
    // is running, and must outlive this. throws std::runtime_error if no video encoder can be
    // created
    explicit EncoderSet(const ObsContext& context, const EncoderSettings& settings = {});

    // releases the encoders; no output may still use them
    ~EncoderSet();

    EncoderSet(const EncoderSet&) = delete;
    EncoderSet& operator=(const EncoderSet&) = delete;

    // the libobs id of the video encoder in use, e.g. obs_x264
    std::string_view video_encoder_id() const;

    // replaces the video encoder with the next candidate that can be created; false if there is
    // none left (x264 is last), leaving the current one. no output may be using the encoder
    bool use_next_video_encoder();

    // asks the running video encoder to make its next frame a keyframe, where it can (see
    // makes_keyframe_on_update); returns at once
    void request_keyframe();

    // changes the bitrate of the video encoder, also while outputs use it, and of those that may
    // replace it; returns at once
    void set_video_bitrate(std::uint32_t kbps);

    // what the encoders were made with, with the bitrate as it is now
    const EncoderSettings& settings() const { return settings_; }

    // the video encoder, for outputs to use
    obs_encoder* video() const;

    // the audio encoders, one for each track of a file and in that order: desktop audio,
    // microphone and the chosen programs, or the one mix of the first two
    std::vector<obs_encoder*> audio() const;

private:
    // creates and connects a video encoder with the given id; empty if libobs refuses
    EncoderPtr create_video_encoder(std::string_view id) const;

    EncoderSettings settings_;
    // the ids to try, best first, and the position of the one in use
    std::vector<std::string_view> candidates_;
    std::size_t current_ = 0;
    EncoderPtr video_;
    std::vector<EncoderPtr> audio_;
};

} // namespace sentiment::obs

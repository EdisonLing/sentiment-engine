// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace sentiment::test {

// what a test media file holds. the packets carry made-up bytes, so the file is a valid container
// but not a playable video
struct TestMedia {
    bool video = true;
    // how many audio tracks, each a stereo AAC track of audio_packets packets
    int audio_tracks = 1;
    int audio_packets = 50;
};

// the payload of audio packet number index of the track, so a test can tell packets apart
std::string test_audio_payload(int track, int index);

// the title write_test_media gives the audio track
std::string test_audio_title(int track);

// writes an MP4 with the tracks the spec asks for; throws std::runtime_error if FFmpeg can't
void write_test_media(const std::filesystem::path& path, const TestMedia& media);

// one audio track of a file: its title and the payloads of its packets, in order
struct AudioTrackContents {
    std::string title;
    std::vector<std::string> packets;
};

// the audio tracks of a file, in order, and the number of all its tracks
struct MediaContents {
    std::vector<AudioTrackContents> audio;
    int tracks = 0;
};
MediaContents read_media_contents(const std::filesystem::path& path);

// the size of the first video frame of a file and how its brightness (the Y plane, 16 for black
// to 235 for white) is spread, so a test can tell a real picture from a black or flat one
struct FrameStats {
    int width = 0;
    int height = 0;
    double mean_luma = 0;
    double luma_deviation = 0;
};
FrameStats read_first_frame_stats(const std::filesystem::path& path);

} // namespace sentiment::test

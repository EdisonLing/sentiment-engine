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

// writes an MP4 with the tracks the spec asks for; throws std::runtime_error if FFmpeg can't
void write_test_media(const std::filesystem::path& path, const TestMedia& media);

// the payloads of every packet of the first audio track of the file, in order, and the number of
// audio tracks and of all tracks in it
struct MediaContents {
    std::vector<std::string> first_audio_packets;
    int audio_tracks = 0;
    int tracks = 0;
};
MediaContents read_media_contents(const std::filesystem::path& path);

} // namespace sentiment::test

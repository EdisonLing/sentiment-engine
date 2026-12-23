// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/audio_extractor.hpp"

#include "temp_directory.hpp"
#include "test_media.hpp"
#include "test_mp4.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using sentiment::obs::extract_audio;
using sentiment::obs::replace_media_with_audio;
using sentiment::test::read_media_contents;
using sentiment::test::test_audio_payload;
using sentiment::test::test_audio_title;
using sentiment::test::TempDirectory;
using sentiment::test::TestMedia;
using sentiment::test::write_file;
using sentiment::test::write_test_media;

// whether any file with the audio's name (a half-written one included) exists next to it
bool anything_left_of(const std::filesystem::path& audio)
{
    for (const auto& entry : std::filesystem::directory_iterator{audio.parent_path()}) {
        if (entry.path().filename().string().starts_with(audio.filename().string())) {
            return true;
        }
    }
    return false;
}

// guards against: an extraction that re-encodes, drops packets or keeps the picture, so the sound
// of a clip changes or the "audio" file is still a video
// expected: the M4A has one audio track whose packets are the original's, byte for byte and in
// order, and the media file is untouched
// how: write an MP4 with video and audio whose audio packets are recognizable, extract, and read
// both files back. the extractor's own read-back check (packet count) can't fail on a file FFmpeg
// wrote correctly, so no test breaks it: it guards against muxer bugs
TEST(AudioExtractorTest, CopiesTheAudioPacketsExactlyAndNothingElse)
{
    TempDirectory directory;
    const auto media = directory.path() / "clip.mp4";
    const auto audio = directory.path() / "clip.m4a";
    write_test_media(media, TestMedia{});

    extract_audio(media, audio);

    const auto extracted = read_media_contents(audio);
    EXPECT_EQ(extracted.tracks, 1);
    ASSERT_EQ(extracted.audio.size(), 1u);
    ASSERT_EQ(extracted.audio[0].packets.size(), 50u);
    for (int i = 0; i < 50; ++i) {
        EXPECT_EQ(extracted.audio[0].packets[i], test_audio_payload(0, i)) << "packet " << i;
    }
    EXPECT_EQ(read_media_contents(media).tracks, 2);
    EXPECT_FALSE(anything_left_of(audio.parent_path() / "clip.m4a.part"));
}

// guards against: a clip with desktop audio and microphone tracks losing one of them when its black
// video is dropped, or the tracks swapping places or names
// expected: both tracks are in the M4A, in the same order, with their titles and every packet
// how: an MP4 with video and two audio tracks, packets and titles recognizable per track
TEST(AudioExtractorTest, KeepsEveryAudioTrackInOrder)
{
    TempDirectory directory;
    const auto media = directory.path() / "two.mp4";
    const auto audio = directory.path() / "two.m4a";
    write_test_media(media, TestMedia{true, 2, 10});

    extract_audio(media, audio);

    const auto extracted = read_media_contents(audio);
    EXPECT_EQ(extracted.tracks, 2);
    ASSERT_EQ(extracted.audio.size(), 2u);
    for (int track = 0; track < 2; ++track) {
        EXPECT_EQ(extracted.audio[track].title, test_audio_title(track));
        ASSERT_EQ(extracted.audio[track].packets.size(), 10u);
        for (int i = 0; i < 10; ++i) {
            EXPECT_EQ(extracted.audio[track].packets[i], test_audio_payload(track, i)) << track << ", packet " << i;
        }
    }
}

// guards against: a failed extraction leaving a file that looks like a result, or one that hides
// the original, since the caller deletes the media file after a success
// expected: every failure throws, and no file with the audio's name or a partial one exists after
// how: a missing file, a file that isn't media, an MP4 without audio, an MP4 whose audio track has
// no packets (the muxer drops the track), an output folder that doesn't exist, and an audio path
// that is a non-empty folder, which fails only at the end, after the partial file is written
TEST(AudioExtractorTest, FailsCleanlyWithoutLeavingAFile)
{
    TempDirectory directory;
    const auto audio = directory.path() / "out.m4a";

    EXPECT_THROW(extract_audio(directory.path() / "missing.mp4", audio), std::runtime_error);

    write_file(directory.path() / "text.mp4", "this is not a media file");
    EXPECT_THROW(extract_audio(directory.path() / "text.mp4", audio), std::runtime_error);

    write_test_media(directory.path() / "silent.mp4", TestMedia{true, 0, 10});
    EXPECT_THROW(extract_audio(directory.path() / "silent.mp4", audio), std::runtime_error);

    write_test_media(directory.path() / "empty.mp4", TestMedia{true, 1, 0});
    EXPECT_THROW(extract_audio(directory.path() / "empty.mp4", audio), std::runtime_error);

    write_test_media(directory.path() / "good.mp4", TestMedia{});
    EXPECT_THROW(extract_audio(directory.path() / "good.mp4", directory.path() / "no folder" / "out.m4a"),
                 std::runtime_error);

    const auto taken = directory.path() / "taken.m4a";
    std::filesystem::create_directory(taken);
    write_file(taken / "inside", "x");
    EXPECT_THROW(extract_audio(directory.path() / "good.mp4", taken), std::runtime_error);
    EXPECT_FALSE(std::filesystem::exists(directory.path() / "taken.m4a.part"));

    EXPECT_FALSE(anything_left_of(audio));
}

TEST(AudioExtractorTest, ReplacesAnOldFileAtTheAudioPath)
{
    TempDirectory directory;
    const auto media = directory.path() / "clip.mp4";
    const auto audio = directory.path() / "clip.m4a";
    write_test_media(media, TestMedia{false, 1, 5});
    write_file(audio, "old contents");

    extract_audio(media, audio);

    EXPECT_EQ(read_media_contents(audio).audio.at(0).packets.size(), 5u);
}

// guards against: deleting footage when the audio couldn't be taken out of it, or leaving the
// original next to a good M4A
// expected: on success the M4A has the media's name with .m4a, the media is gone and the M4A's path
// is returned; on failure nothing changes and the media's path is returned
// how: one MP4 with audio, one without
TEST(AudioExtractorTest, ReplacesTheMediaOnlyWhenTheAudioWasExtracted)
{
    TempDirectory directory;
    const auto with_audio = directory.path() / "a.mp4";
    write_test_media(with_audio, TestMedia{});
    EXPECT_EQ(replace_media_with_audio(with_audio), directory.path() / "a.m4a");
    EXPECT_FALSE(std::filesystem::exists(with_audio));
    EXPECT_EQ(read_media_contents(directory.path() / "a.m4a").audio.at(0).packets.size(), 50u);

    const auto silent = directory.path() / "b.mp4";
    write_test_media(silent, TestMedia{true, 0, 10});
    EXPECT_EQ(replace_media_with_audio(silent), silent);
    EXPECT_TRUE(std::filesystem::exists(silent));
    EXPECT_FALSE(std::filesystem::exists(directory.path() / "b.m4a"));
}

} // namespace

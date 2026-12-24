// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/audio_extractor.hpp"

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
}

#include <obs.h>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace sentiment::obs {

namespace {

// closes an input file
struct InputClose {
    void operator()(AVFormatContext* context) const noexcept { avformat_close_input(&context); }
};
using InputPtr = std::unique_ptr<AVFormatContext, InputClose>;

// frees an output file's context, closing the file it writes to
struct OutputFree {
    void operator()(AVFormatContext* context) const noexcept
    {
        if (context) {
            if (!(context->oformat->flags & AVFMT_NOFILE)) {
                avio_closep(&context->pb);
            }
            avformat_free_context(context);
        }
    }
};
using OutputPtr = std::unique_ptr<AVFormatContext, OutputFree>;

// frees a packet
struct PacketFree {
    void operator()(AVPacket* packet) const noexcept { av_packet_free(&packet); }
};
using PacketPtr = std::unique_ptr<AVPacket, PacketFree>;

// the path as the UTF-8 text FFmpeg expects
std::string utf8(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return std::string{reinterpret_cast<const char*>(text.data()), text.size()};
}

// the error text of an FFmpeg error code
std::string describe(int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return text;
}

// throws with the step that failed and why, if the FFmpeg call returned an error
void check(int code, const char* step)
{
    if (code < 0) {
        throw std::runtime_error{std::string{step} + ": " + describe(code)};
    }
}

// opens the media file and finds its streams
InputPtr open_input(const std::filesystem::path& path)
{
    AVFormatContext* raw = nullptr;
    check(avformat_open_input(&raw, utf8(path).c_str(), nullptr, nullptr), "can't open the media file");
    InputPtr input{raw};
    check(avformat_find_stream_info(input.get(), nullptr), "can't read the media file's streams");
    return input;
}

// writes every packet of the audio streams to the file as the tracks of an M4A, in the same order
// and with their titles, and returns how many packets it wrote
int write_audio_tracks(AVFormatContext* input, const std::vector<int>& audio_streams, const std::filesystem::path& file)
{
    AVFormatContext* raw = nullptr;
    check(avformat_alloc_output_context2(&raw, nullptr, "ipod", utf8(file).c_str()), "can't create the M4A");
    OutputPtr output{raw};

    // the track of each input stream, empty for one that isn't copied
    std::vector<AVStream*> tracks(input->nb_streams);
    for (const int index : audio_streams) {
        const AVStream* source = input->streams[index];
        AVStream* track = avformat_new_stream(output.get(), nullptr);
        if (!track) {
            throw std::runtime_error{"can't add an audio track to the M4A"};
        }
        check(avcodec_parameters_copy(track->codecpar, source->codecpar), "can't copy the audio parameters");
        // FFmpeg reads a track's title from an MP4 as "name", and has no such field when it writes an
        // M4A, where the handler's name says what the track is
        if (const AVDictionaryEntry* title = av_dict_get(source->metadata, "name", nullptr, 0)) {
            check(av_dict_set(&track->metadata, "handler_name", title->value, 0), "can't copy the audio track's title");
        }
        // the container picks its own tag for the codec
        track->codecpar->codec_tag = 0;
        tracks[index] = track;
    }

    check(avio_open(&output->pb, utf8(file).c_str(), AVIO_FLAG_WRITE), "can't open the M4A for writing");
    check(avformat_write_header(output.get(), nullptr), "can't write the M4A's header");

    const PacketPtr packet{av_packet_alloc()};
    if (!packet) {
        throw std::runtime_error{"out of memory"};
    }
    int written = 0;
    int result = 0;
    while ((result = av_read_frame(input, packet.get())) >= 0) {
        if (const AVStream* track = tracks.at(packet->stream_index)) {
            av_packet_rescale_ts(packet.get(), input->streams[packet->stream_index]->time_base, track->time_base);
            packet->stream_index = track->index;
            packet->pos = -1;
            check(av_interleaved_write_frame(output.get(), packet.get()), "can't write an audio packet");
            ++written;
        }
        av_packet_unref(packet.get());
    }
    if (result != AVERROR_EOF) {
        check(result, "can't read the media file");
    }
    check(av_write_trailer(output.get()), "can't finish the M4A");
    return written;
}

// the indexes of the audio streams, in order
std::vector<int> audio_stream_indexes(const AVFormatContext* input)
{
    std::vector<int> indexes;
    for (unsigned i = 0; i < input->nb_streams; ++i) {
        if (input->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            indexes.push_back(static_cast<int>(i));
        }
    }
    return indexes;
}

// counts the packets of the file, which must hold this many audio tracks and nothing else; throws
// if it doesn't
int count_audio_packets(const std::filesystem::path& path, std::size_t tracks)
{
    InputPtr input = open_input(path);
    if (input->nb_streams != tracks || audio_stream_indexes(input.get()).size() != tracks) {
        throw std::runtime_error{"the M4A doesn't hold exactly the audio tracks of the original"};
    }
    const PacketPtr packet{av_packet_alloc()};
    int count = 0;
    int result = 0;
    while ((result = av_read_frame(input.get(), packet.get())) >= 0) {
        ++count;
        av_packet_unref(packet.get());
    }
    if (result != AVERROR_EOF) {
        check(result, "can't read the M4A back");
    }
    return count;
}

} // namespace

// the work happens in a partial file next to the target, which only becomes the target once it
// has been read back and matches
void extract_audio(const std::filesystem::path& media, const std::filesystem::path& audio)
{
    InputPtr input = open_input(media);
    const std::vector<int> audio_streams = audio_stream_indexes(input.get());
    if (audio_streams.empty()) {
        throw std::runtime_error{"the media file has no audio track"};
    }

    std::filesystem::path partial = audio;
    partial += ".part";
    try {
        const int written = write_audio_tracks(input.get(), audio_streams, partial);
        if (written == 0) {
            throw std::runtime_error{"the media file's audio has no packets"};
        }
        if (count_audio_packets(partial, audio_streams.size()) != written) {
            throw std::runtime_error{"the M4A doesn't hold every audio packet of the original"};
        }
        std::filesystem::rename(partial, audio);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        throw;
    }
}

// the media file is deleted only once the M4A has the final name, so a crash in between leaves both
std::filesystem::path replace_media_with_audio(const std::filesystem::path& media)
{
    std::filesystem::path audio = media;
    audio.replace_extension(".m4a");
    try {
        extract_audio(media, audio);
    } catch (const std::exception& error) {
        blog(LOG_WARNING, "can't take the audio out of %s, keeping the file: %s", utf8(media).c_str(), error.what());
        return media;
    }
    std::error_code ignored;
    std::filesystem::remove(media, ignored);
    if (ignored) {
        blog(LOG_WARNING, "the audio is in %s, but the original %s couldn't be deleted", utf8(audio).c_str(),
             utf8(media).c_str());
    }
    return audio;
}

} // namespace sentiment::obs
